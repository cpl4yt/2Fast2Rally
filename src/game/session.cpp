#include "game/session.h"
#include "game/serverList.h"
#include "game/surface.h"
#include "core/log.h"
#include <pe/net/netAddr.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace rally {
	namespace {
		// Connections beyond the partner, so a surplus joiner stays long enough to be told why.
		constexpr size_t kSparePeers = 4;
		constexpr double kHelloGrace = 10.0;       // a connection that never introduces itself is dropped
		constexpr double kGuessWindow = 60.0;
		constexpr size_t kMaxGuesses = 10;         // wrong passwords per window, from everyone together (a relay hides who)
		constexpr size_t kMaxPacket = 8 * 1024;    // far more than any message here needs

		double nowSeconds() {
			return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
		}

		// --- Values from the other side: the wrong type or a missing one is `def`, the rest is clamped. ---
		bool parseObject(const std::string& d, nlohmann::json& j) {
			j = nlohmann::json::parse(d, nullptr, false);
			return j.is_object();
		}
		double numberOf(const nlohmann::json& j, const char* key, double def, double lo, double hi) {
			auto it = j.find(key);
			if (it == j.end() || !it->is_number()) return def;
			double v = it->get<double>();
			return std::isfinite(v) ? std::clamp(v, lo, hi) : def;
		}
		int intOf(const nlohmann::json& j, const char* key, int def, int lo, int hi) { return (int)numberOf(j, key, def, lo, hi); }
		bool boolOf(const nlohmann::json& j, const char* key, bool def) {
			auto it = j.find(key);
			return it != j.end() && it->is_boolean() ? it->get<bool>() : def;
		}
		std::string textOf(const nlohmann::json& j, const char* key, size_t maxLen) {
			auto it = j.find(key);
			return it != j.end() && it->is_string() ? serverList::sanitizeText(it->get<std::string>(), maxLen) : std::string();
		}
		// An array of exactly n sensible numbers.
		bool vectorOf(const nlohmann::json& j, const char* key, size_t n, double limit) {
			auto it = j.find(key);
			if (it == j.end() || !it->is_array() || it->size() != n) return false;
			for (const auto& v : *it) if (!v.is_number() || !(std::fabs(v.get<double>()) <= limit)) return false;
			return true;
		}

		nlohmann::json cleanStart(const nlohmann::json& in) {
			nlohmann::json out = { {"stage", intOf(in, "stage", 0, 0, 10000)}, {"car", intOf(in, "car", 0, 0, 10000)},
				{"weather", intOf(in, "weather", 0, 0, 2)}, {"timeOfDay", intOf(in, "timeOfDay", 0, 0, 2)},
				{"driverIsHost", boolOf(in, "driverIsHost", true)}, {"rally", boolOf(in, "rally", false)},
				{"rallyIndex", intOf(in, "rallyIndex", 0, 0, 999)}, {"rallyCount", intOf(in, "rallyCount", 1, 1, 1000)},
				{"rallyTotal", numberOf(in, "rallyTotal", 0, 0, 1e6)}, {"rallyEvent", intOf(in, "rallyEvent", 0, 0, 10000)} };
			auto it = in.find("resume");
			if (it == in.end() || !it->is_object()) return out;
			const nlohmann::json& r = *it;
			nlohmann::json resume = { {"time", numberOf(r, "time", 0, 0, 1e5)}, {"progress", numberOf(r, "progress", 0, -1000, 1e5)},
				{"penalties", numberOf(r, "penalties", 0, 0, 1e5)}, {"resets", intOf(r, "resets", 0, 0, 100000)},
				{"splitIndex", intOf(r, "splitIndex", 0, 0, 2)},
				{"split0", numberOf(r, "split0", 0, 0, 1e5)}, {"split1", numberOf(r, "split1", 0, 0, 1e5)} };
			if (vectorOf(r, "pos", 3, 1e5) && vectorOf(r, "rot", 4, 1.5)) { resume["pos"] = r["pos"]; resume["rot"] = r["rot"]; }
			out["resume"] = std::move(resume);
			return out;
		}

		// Only what was sent: the game keeps its own value for the rest.
		nlohmann::json cleanStageEvent(const nlohmann::json& in) {
			nlohmann::json out = { {"kind", textOf(in, "kind", 16)}, {"text", textOf(in, "text", 80)} };
			auto sent = [&](const char* key) { auto it = in.find(key); return it != in.end() && it->is_number(); };
			if (sent("seconds")) out["seconds"] = numberOf(in, "seconds", 4, 0, 10);
			for (const char* key : { "stageTime", "penalties", "split0", "split1" }) if (sent(key)) out[key] = numberOf(in, key, 0, 0, 1e5);
			for (const char* key : { "resets", "cuts" }) if (sent(key)) out[key] = intOf(in, key, 0, 0, 100000);
			return out;
		}

		// False if there is no sense in it; indices are brought into range.
		bool cleanCar(CarStatePacket& p) {
			auto ok = [](double v, double limit) { return std::fabs(v) <= limit; };   // false for NaN too
			bool good = ok(p.simTime, 1e9) && ok(p.stageTime, 1e5) && ok(p.progress, 1e5) && ok(p.steerAngle, 100) && ok(p.steerInput, 100)
				&& ok(p.rpm, 1e5) && ok(p.throttle, 100) && ok(p.brake, 100) && ok(p.boost, 100) && ok(p.speed, 1e4) && ok(p.dirt, 100)
				&& ok(p.damage, 100) && ok(p.penalties, 1e5) && ok(p.impactStrength, 1e9);
			float turn = 0;
			for (int i = 0; i < 3; ++i) good = good && ok(p.pos[i], 1e5) && ok(p.vel[i], 1e4);
			for (int i = 0; i < 4; ++i) {
				good = good && ok(p.rot[i], 1.5) && ok(p.wheelOffset[i], 100) && ok(p.spinRate[i], 1e6) && ok(p.slip[i], 1e6);
				turn += p.rot[i] * p.rot[i];
				if (p.surface[i] >= (uint8_t)Surface::Count) p.surface[i] = 0;
			}
			for (int i = 0; i < 2; ++i) good = good && ok(p.splitTimes[i], 1e5);
			if (p.splitIndex > 2) p.splitIndex = 2;
			p.gear = (int8_t)std::clamp((int)p.gear, -1, 9);
			return good && turn > 0.25f;
		}
	}

	bool Session::Budget::spend(double perSecond, double burst, double now) {
		tokens = tokens < 0.0 ? burst : std::min(burst, tokens + (now - at) * perSecond);
		at = now;
		if (tokens < 1.0) return false;
		tokens -= 1.0;
		return true;
	}

	std::string Session::sanitizeName(const std::string& name) {
		std::string out;
		for (char c : name) if (c >= 32 && c < 127 && out.size() < 20) out += c;
		size_t a = out.find_first_not_of(' '), b = out.find_last_not_of(' ');
		return a == std::string::npos ? std::string("Player") : out.substr(a, b - a + 1);
	}

	nlohmann::json LobbyState::toJson() const {
		return { {"hostName", hostName}, {"clientName", clientName}, {"clientConnected", clientConnected},
			{"driverIsHost", driverIsHost}, {"stage", stage}, {"car", car}, {"weather", weather},
			{"timeOfDay", timeOfDay}, {"hostReady", hostReady}, {"clientReady", clientReady}, {"rally", rally}, {"event", event} };
	}

	void LobbyState::fromJson(const nlohmann::json& j) {
		hostName = Session::sanitizeName(textOf(j, "hostName", 20));
		clientName = textOf(j, "clientName", 20);
		clientConnected = boolOf(j, "clientConnected", clientConnected);
		driverIsHost = boolOf(j, "driverIsHost", driverIsHost);
		stage = intOf(j, "stage", stage, 0, 10000);
		car = intOf(j, "car", car, 0, 10000);
		weather = intOf(j, "weather", weather, 0, 2);
		timeOfDay = intOf(j, "timeOfDay", timeOfDay, 0, 2);
		hostReady = boolOf(j, "hostReady", hostReady);
		clientReady = boolOf(j, "clientReady", clientReady);
		rally = boolOf(j, "rally", rally);
		event = intOf(j, "event", event, 0, 10000);
	}

	void packCar(const CarVisual& v, CarStatePacket& p) {
		p.pos[0] = v.position.x; p.pos[1] = v.position.y; p.pos[2] = v.position.z;
		p.rot[0] = v.rotation.x; p.rot[1] = v.rotation.y; p.rot[2] = v.rotation.z; p.rot[3] = v.rotation.w;
		p.vel[0] = v.velocity.x; p.vel[1] = v.velocity.y; p.vel[2] = v.velocity.z;
		p.steerAngle = v.steerAngle; p.steerInput = v.steerInput;
		for (int i = 0; i < 4; ++i) {
			p.wheelOffset[i] = v.wheelOffset[i]; p.spinRate[i] = v.wheelSpinRate[i];
			p.slip[i] = v.wheelSlip[i]; p.surface[i] = v.wheelSurface[i];
		}
		p.contact = v.wheelContact; p.handbrake = (uint8_t)((v.handbrake ? 1 : 0) | (v.shifterOff ? 2 : 0));
		p.gear = (int8_t)v.gear; p.rpm = v.rpm; p.throttle = v.throttle; p.brake = v.brake;
		p.boost = v.boost; p.speed = v.speed; p.dirt = v.dirt; p.damage = v.damage; p.lightsBroken = v.lightsBroken;
		for (int i = 0; i < dent::Count; ++i) p.dents[i] = v.dents.zone[i];
	}

	void unpackCar(const CarStatePacket& p, CarVisual& v) {
		v.position = { p.pos[0], p.pos[1], p.pos[2] };
		v.rotation = pe::Quat(p.rot[3], p.rot[0], p.rot[1], p.rot[2]);   // w comes first here, last on the wire
		v.velocity = { p.vel[0], p.vel[1], p.vel[2] };
		v.steerAngle = p.steerAngle; v.steerInput = p.steerInput;
		for (int i = 0; i < 4; ++i) {
			v.wheelOffset[i] = p.wheelOffset[i]; v.wheelSpinRate[i] = p.spinRate[i];
			v.wheelSlip[i] = p.slip[i]; v.wheelSurface[i] = p.surface[i];
		}
		v.wheelContact = p.contact; v.handbrake = (p.handbrake & 1) != 0; v.shifterOff = (p.handbrake & 2) != 0;
		v.gear = p.gear; v.rpm = p.rpm; v.throttle = p.throttle; v.brake = p.brake;
		v.boost = p.boost; v.speed = p.speed; v.dirt = p.dirt; v.damage = p.damage; v.lightsBroken = p.lightsBroken;
		for (int i = 0; i < dent::Count; ++i) v.dents.zone[i] = p.dents[i];
	}

	bool Session::host(uint16_t port, const std::string& name, const std::string& password) {
		stop();
		myName_ = sanitizeName(name);
		password_ = password;
		port_ = port;
		if (!net_.startHost(port, 1 + kSparePeers)) return false;
		log::info("session: hosting on UDP %u", port);
		return true;
	}

	bool Session::hostOnline(const std::string& relayHost, uint16_t relayPort, const std::string& name, const std::string& password) {
		stop();
		myName_ = sanitizeName(name);
		password_ = password;
		if (!net_.startRelayHost(relayHost, relayPort, 1 + kSparePeers, serverList::kGameId)) return false;
		log::info("session: hosting through the relay at %s:%u", relayHost.c_str(), relayPort);
		return true;
	}

	bool Session::join(const std::string& address, uint16_t port, const std::string& name, const std::string& password) {
		last_ = { false, address, "", name, password, port };
		return rejoin();
	}

	bool Session::joinRoom(const std::string& relayHost, uint16_t relayPort, const std::string& code, const std::string& name, const std::string& password) {
		last_ = { true, relayHost, code, name, password, relayPort };
		return rejoin();
	}

	bool Session::rejoin() {
		stop();
		myName_ = sanitizeName(last_.name);
		port_ = last_.port;
		bool ok = last_.room ? net_.startRelayClient(last_.address, last_.port, last_.code, serverList::kGameId) : net_.startClient(last_.address, last_.port);
		if (!ok) return false;
		if (last_.room) log::info("session: joining room %s through the relay at %s:%u", last_.code.c_str(), last_.address.c_str(), last_.port);
		else log::info("session: connecting to %s:%u", last_.address.c_str(), last_.port);
		return true;
	}

	void Session::stop() {
		net_.stop();
		partner_ = false;
		partnerPeer_ = 0;
		partnerName_.clear();
		password_.clear();
		badPasswords_.clear();
		waiting_.clear();
		carBudget_ = otherBudget_ = Budget{};
		relayReported_ = relayLossReported_ = false;
	}

	std::string Session::pingText() const {
		char buf[32];
		std::snprintf(buf, sizeof buf, "%u ms%s", net_.roundTripMs(isHost() && !relayed() ? partnerPeer_ : 0), relayed() ? " to relay" : "");
		return buf;
	}

	// Only ever to the partner: others may be connected, on their way in or out.
	void Session::sendReliable(Msg t, const std::string& payload) {
		if (!net_.isActive()) return;
		if (!isHost()) net_.sendToServer(t, payload);
		else if (partner_) net_.sendTo(partnerPeer_, t, payload);
	}

	void Session::stopWaiting(uint32_t peer) {
		waiting_.erase(std::remove_if(waiting_.begin(), waiting_.end(), [&](const Waiting& w) { return w.peer == peer; }), waiting_.end());
	}

	void Session::refuse(uint32_t peer, const std::string& reason) {
		stopWaiting(peer);
		log::info("session: refused a player: %s", reason.c_str());
		net_.sendTo(peer, Msg::Rejected, reason);
		net_.kick(peer);   // once the reason is out
	}

	void Session::kickPartner(const std::string& reason) {
		if (isHost() && partner_) refuse(partnerPeer_, reason);   // poll() reports the disconnect
	}

	void Session::hostHello(uint32_t peer, const std::string& data, std::vector<NetEvent>& out) {
		nlohmann::json j;
		if (!parseObject(data, j) || intOf(j, "protocolVersion", 0, 0, 1000000) != (int)kProtocolVersion) {
			refuse(peer, "Version mismatch - both players need the same build of 2Fast2Rally.");
			return;
		}
		if (!password_.empty()) {
			double now = nowSeconds();
			badPasswords_.erase(std::remove_if(badPasswords_.begin(), badPasswords_.end(), [&](double t) { return now - t > kGuessWindow; }), badPasswords_.end());
			if (badPasswords_.size() >= kMaxGuesses) { refuse(peer, "Too many wrong passwords. Try again in a minute."); return; }
			auto it = j.find("password");
			std::string given = it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
			if (!serverList::constantTimeEqual(given, password_)) {
				badPasswords_.push_back(now);
				refuse(peer, given.empty() ? "This rally needs a password." : "Wrong password.");
				return;
			}
		}
		if (partner_) { refuse(peer, "This rally already has a co-driver."); return; }
		stopWaiting(peer);
		partner_ = true;
		partnerPeer_ = peer;
		partnerName_ = sanitizeName(textOf(j, "name", 20));
		carBudget_ = otherBudget_ = Budget{};
		NetEvent ne{ NetEvent::Connected };
		ne.text = partnerName_;
		out.push_back(ne);
		log::info("session: %s joined", partnerName_.c_str());
	}

	void Session::poll(std::vector<NetEvent>& out) {
		if (!net_.isActive()) return;
		const bool hosting = isHost(), relay = relayed();
		std::vector<pe::NetworkManager::Event> evs;
		net_.poll(evs, 0);
		const double now = nowSeconds();

		if (hosting && relay) {
			using State = pe::NetworkManager::RelayState;
			if (!relayReported_ && net_.relayState() == State::Ready) {
				relayReported_ = true;
				log::info("session: room %s is open", net_.relayCode().c_str());
				out.push_back(NetEvent{ NetEvent::RelayReady });
			}
			if (!relayLossReported_ && net_.relayState() == State::Failed) {
				relayLossReported_ = true;
				NetEvent ne{ NetEvent::RelayLost };
				ne.text = serverList::sanitizeText(net_.relayError(), 120);
				log::warn("session: relay: %s", ne.text.c_str());
				out.push_back(ne);
			}
		}

		for (auto& e : evs) {
			if (e.kind == pe::NetworkManager::Event::PeerConnect) {
				if (!hosting) {
					nlohmann::json hello = { {"name", myName_}, {"protocolVersion", kProtocolVersion} };
					if (!last_.password.empty()) hello["password"] = last_.password;
					net_.sendToServer(Msg::Hello, hello.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
				}
				else if (e.limited) refuse(e.peer, "Too many connection attempts. Wait a few seconds and try again.");
				else waiting_.push_back({ e.peer, now });
				continue;
			}
			if (e.kind == pe::NetworkManager::Event::PeerDisconnect) {
				if (hosting) stopWaiting(e.peer);
				if (hosting && (!partner_ || e.peer != partnerPeer_)) continue;
				NetEvent ne{ NetEvent::Disconnected };
				// A relay says why: a wrong code, a full room, the host leaving.
				if (!hosting && relay) ne.text = serverList::sanitizeText(net_.relayError(), 120);
				if (!hosting && ne.text.empty()) ne.text = partner_ ? "Lost the connection to the host." : "No answer from the host.";
				partner_ = false;
				partnerPeer_ = 0;
				out.push_back(ne);
				log::info("session: disconnected. %s", ne.text.c_str());
				if (!hosting) { net_.stop(); return; }
				continue;
			}
			if (e.data.size() > kMaxPacket) continue;
			if (hosting) {
				if (!partner_ || e.peer != partnerPeer_) {
					// Nothing but Hello before the handshake, and nothing at all from someone on their way out.
					bool waiting = std::any_of(waiting_.begin(), waiting_.end(), [&](const Waiting& w) { return w.peer == e.peer; });
					if (waiting && e.is(Msg::Hello)) hostHello(e.peer, e.data, out);
					continue;
				}
				if (!(e.is(Msg::CarState) ? carBudget_.spend(90, 90, now) : otherBudget_.spend(20, 60, now))) continue;
			}
			else if (e.is(Msg::Rejected)) {
				NetEvent ne{ NetEvent::Rejected };
				ne.text = serverList::sanitizeText(e.data, 120);
				if (ne.text.empty()) ne.text = "The host refused the connection.";
				log::info("session: refused: %s", ne.text.c_str());
				out.push_back(ne);
				net_.stop();
				partner_ = false;
				return;
			}
			else if (!partner_ && !e.is(Msg::Lobby)) continue;   // the first lobby is our welcome
			message(e.as<Msg>(), e.data, out);
		}

		for (size_t i = 0; i < waiting_.size();) {
			if (now - waiting_[i].since < kHelloGrace) { ++i; continue; }
			net_.drop(waiting_[i].peer);
			waiting_.erase(waiting_.begin() + (std::ptrdiff_t)i);
		}
	}

	// A message from the other player.
	void Session::message(Msg type, const std::string& d, std::vector<NetEvent>& out) {
		const bool hosting = isHost();
		nlohmann::json j;
		auto push = [&](NetEvent::Kind kind) -> NetEvent& { out.push_back(NetEvent{ kind }); return out.back(); };
		switch (type) {
		// --- the host's to send ---
		case Msg::Lobby:
			if (hosting || !parseObject(d, j)) break;
			if (!partner_) {
				partner_ = true;
				partnerName_ = sanitizeName(textOf(j, "hostName", 20));
				push(NetEvent::Connected).text = partnerName_;
			}
			push(NetEvent::Lobby).json = j;   // LobbyState::fromJson checks it
			break;
		case Msg::StartStage: if (!hosting && parseObject(d, j)) push(NetEvent::Start).json = cleanStart(j); break;
		case Msg::BackToLobby: if (!hosting) push(NetEvent::BackToLobby); break;
		// --- the client's ---
		case Msg::LobbyRequest: if (hosting && parseObject(d, j)) push(NetEvent::LobbyRequest).json = { {"ready", boolOf(j, "ready", false)} }; break;
		// --- either's ---
		case Msg::StageEvent: if (parseObject(d, j)) push(NetEvent::StageEvent).json = cleanStageEvent(j); break;
		case Msg::CarState: {
			CarStatePacket p;
			if (d.size() != sizeof p) break;
			std::memcpy(&p, d.data(), sizeof p);
			if (cleanCar(p)) push(NetEvent::CarState).car = p;
			break;
		}
		case Msg::NoteCall: {
			uint32_t v;
			if (d.size() != sizeof v) break;
			std::memcpy(&v, d.data(), sizeof v);
			push(NetEvent::NoteCall).value = (int)std::min<uint32_t>(v, 1000000);
			break;
		}
		case Msg::Pause: push(NetEvent::Pause).value = !d.empty() && d[0] ? 1 : 0; break;
		case Msg::Chat: push(NetEvent::Chat).text = serverList::sanitizeText(d, 120); break;
		default: break;
		}
	}

	void Session::sendLobby(const LobbyState& l) { sendReliable(Msg::Lobby, l.toJson().dump()); }
	void Session::sendLobbyRequest(const nlohmann::json& j) { sendReliable(Msg::LobbyRequest, j.dump()); }
	void Session::sendStart(const nlohmann::json& j) { sendReliable(Msg::StartStage, j.dump()); }
	void Session::sendStageEvent(const nlohmann::json& j) { sendReliable(Msg::StageEvent, j.dump()); }
	void Session::sendBackToLobby() { sendReliable(Msg::BackToLobby, ""); }
	void Session::sendChat(const std::string& text) { sendReliable(Msg::Chat, text); }
	void Session::sendPause(bool p) { sendReliable(Msg::Pause, std::string(1, p ? 1 : 0)); }

	void Session::sendNoteCall(int index) {
		uint32_t v = (uint32_t)index;
		sendReliable(Msg::NoteCall, std::string(reinterpret_cast<const char*>(&v), 4));
	}

	void Session::sendCarState(const CarStatePacket& p) {
		if (!net_.isActive()) return;
		std::string payload(reinterpret_cast<const char*>(&p), sizeof p);
		if (!isHost()) net_.sendToServerUnreliable(Msg::CarState, payload);
		else if (partner_) net_.sendToUnreliable(partnerPeer_, Msg::CarState, payload);
	}

	std::vector<std::string> Session::localAddresses() { return pe::net::localIPv4(); }
}
