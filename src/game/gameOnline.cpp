// Hosting and joining, directly or online. Online both players connect out to a
// relay server and are matched by a room code; the website's server list says
// which relay to use and which rooms are open.
#include "game/game.h"
#include "core/log.h"
#include "core/ui.h"
#include <pe/net/relayProtocol.h>
#include <cstdlib>

namespace rally {
	namespace { constexpr float kConnectTimeout = 12.0f; }

	std::string Game::onlineName() const {
		return auto_.netHost ? "HostBot" : auto_.netJoin ? "NavBot" : settings().playerName;
	}

	std::string Game::listUrl() const {
		std::string url = !auto_.listUrl.empty() ? auto_.listUrl : settings().listUrl;
		while (!url.empty() && url.back() == '/') url.pop_back();
		return serverList::validListUrl(url) ? url : std::string(serverList::kDefaultListUrl);
	}

	void Game::startHosting(bool online) {
		cancelOnline();
		joinStatus_.clear();
		if (!online) {
			int port = settings().port;
			if (session_.host((uint16_t)port, onlineName(), hostPassword_)) openHostedLobby();
			else joinStatus_ = "Could not open UDP port " + std::to_string(port) + " (already in use?)";
			return;
		}
		pending_ = Pending::Host;
		findRelay();
	}

	void Game::openHostedLobby() {
		lobby_ = LobbyState{};
		lobby_.hostName = Session::sanitizeName(onlineName());
		lobby_.stage = stageIndex_;
		lobby_.car = carIndex_;
		lobby_.weather = (int)weather_;
		lobby_.timeOfDay = (int)timeOfDay_;
		lobby_.hostReady = auto_.netHost;
		openScreen(Screen::Lobby);
	}

	// `target` is a room code, an address, or "address:port".
	void Game::startJoin(const std::string& target) {
		cancelOnline();
		std::string code = target.find_first_of(".:") == std::string::npos ? pe::relay::normalizeCode(target) : std::string();
		if (!code.empty()) {
			pending_ = Pending::Join;
			pendingCode_ = code;
			joinStatus_ = "Looking for room " + pe::relay::prettyCode(code) + "...";
			findRelay();
			return;
		}
		std::string address = target;
		int port = settings().port;
		size_t colon = address.rfind(':');
		if (colon != std::string::npos) {
			int p = std::atoi(address.c_str() + colon + 1);
			if (p > 0 && p < 65536) port = p;
			address = address.substr(0, colon);
		}
		connectTimer_ = 0;
		if (session_.join(address, (uint16_t)port, onlineName(), joinPassword_)) joinStatus_ = "Connecting to " + address + "...";
		else joinStatus_ = "Could not resolve " + address;
	}

	void Game::joinRoom(const std::string& relayHost, int relayPort, const std::string& code) {
		cancelOnline();
		connectTimer_ = 0;
		if (session_.joinRoom(relayHost, (uint16_t)relayPort, code, onlineName(), joinPassword_)) joinStatus_ = "Joining room " + pe::relay::prettyCode(code) + "...";
		else joinStatus_ = "Couldn't find the relay server. Check your internet connection.";
	}

	// Drops the connection, or whatever was being set up.
	void Game::cancelOnline() {
		session_.stop();
		pending_ = Pending::None;
		relayLost_.clear();
		roomInfoSent_.clear();
		roomInfoAt_ = 0;
	}

	// A relay named by hand needs no list; pumpOnline() carries on either way.
	void Game::findRelay() {
		if (auto_.relayAddress.empty() && settings().relayAddress.empty()) listFetch_.start(listUrl());
	}

	void Game::pumpOnline(float dt) {
		std::vector<serverList::Entry> games;
		std::vector<serverList::Relay> relays;
		std::string error;
		bool ok = false;
		if (listFetch_.take(games, relays, error, ok)) {
			games_ = std::move(games);
			relays_ = std::move(relays);
			listStatus_ = ok ? std::string() : error;
			listPage_ = 0;
			if (!ok) log::warn("online: %s", error.c_str());
		}
		if (pending_ != Pending::None && !listFetch_.busy()) useRelay();

		// Neither a silent host nor a silent relay is waited for any longer than this.
		bool openingRoom = session_.isHost() && session_.relayed() && session_.roomCode().empty() && relayLost_.empty();
		bool joining = session_.active() && !session_.isHost() && !session_.partnerConnected();
		if (openingRoom || joining) {
			connectTimer_ += dt;
			if (connectTimer_ > kConnectTimeout) {
				joinStatus_ = openingRoom || session_.relayed() ? "No answer from the relay server. Try again in a moment."
					: "No answer from host. Check the address, port and firewall.";
				cancelOnline();
			}
		}
		publishRoom();
	}

	// The list has answered: go on with what was waiting for a relay.
	void Game::useRelay() {
		const bool hosting = pending_ == Pending::Host;
		pending_ = Pending::None;
		const std::string fallback = hosting ? " Switch off 'Host online' to host directly." : "";
		serverList::Relay relay;
		const std::string& named = !auto_.relayAddress.empty() ? auto_.relayAddress : settings().relayAddress;
		if (!named.empty()) {
			if (!serverList::parseEndpoint(named, relay)) { joinStatus_ = "The relay address isn't valid (host or host:port)."; return; }
		}
		else if (!relays_.empty()) {
			relay = relays_.front();
			// A listed room says which relay carries it.
			if (!hosting) for (const serverList::Entry& e : games_) if (e.room == pendingCode_) relay = { e.host, e.port };
		}
		else {
			joinStatus_ = (listStatus_.empty() ? std::string("No relay server is online right now.") : listStatus_) + fallback;
			return;
		}
		if (!hosting) { joinRoom(relay.host, relay.port, pendingCode_); return; }
		connectTimer_ = 0;
		// The lobby opens once the relay has given us a room (NetEvent::RelayReady).
		if (!session_.hostOnline(relay.host, (uint16_t)relay.port, onlineName(), hostPassword_))
			joinStatus_ = "Couldn't find the relay server. Check your internet connection." + fallback;
	}

	// Hosting online: keeps our entry in the online list current.
	void Game::publishRoom() {
		if (!session_.isHost() || session_.roomCode().empty() || !relayLost_.empty()) return;
		if (!settings().listOnline || auto_.unlisted || pe::Window::time() < roomInfoAt_) return;
		roomInfoAt_ = pe::Window::time() + 2.0;
		// A stage in progress counts as full: a dropped partner's seat is kept for them.
		const bool driving = screen_ == Screen::Stage;
		nlohmann::json info = { {"name", Session::sanitizeName(onlineName()) + "'s rally"},
			{"players", driving || session_.partnerConnected() ? 2 : 1}, {"maxPlayers", 2},
			{"specialty", driving && stageIndex_ < (int)stageDefs_.size() ? stageDefs_[stageIndex_].name : std::string("In the lobby")},
			{"protocol", kProtocolVersion}, {"version", PE_GAME_VERSION}, {"hasPassword", !hostPassword_.empty()} };
		std::string text = info.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
		if (text == roomInfoSent_) return;
		session_.setRoomInfo(text);
		roomInfoSent_ = text;
	}

	// ------------------------------------------------------------------
	void Game::screenHostMenu() {
		float s = ui::s();
		int H = pe::ui::screenSize().y;
		Settings& cfg = settings();
		float x = 90 * s, y = H * 0.12f, w = 640 * s, h = 56 * s, g = 12 * s;
		ui::text("HOST CO-OP", x, y, 70 * s, ui::kAccent, ui::Left, true);
		y += 100 * s;
		ui::textField({ x, y, w, h }, "Your name", cfg.playerName, 20); y += h + g;
		ui::textField({ x, y, w, h }, "Password (optional)", hostPassword_, 32); y += h + g;
		ui::toggle({ x, y, w, h }, "Host online", cfg.hostOnline); y += h + g;
		if (cfg.hostOnline) {
			ui::toggle({ x, y, w, h }, "Show in Online rallies", cfg.listOnline); y += h + g * 2;
			ui::text("Your partner joins with a room code. No router setup:", x, y, 20 * s, ui::kTextDim);
			ui::text("both of you connect to a relay server.", x, y + 26 * s, 20 * s, ui::kTextDim);
			y += 70 * s;
		}
		else {
			ui::textField({ x, y, w, h }, "UDP port", portText_, 5); y += h + g * 2;
			ui::text("Your partner joins using one of these addresses:", x, y, 22 * s, ui::kTextDim); y += 32 * s;
			static std::vector<std::string> ips = Session::localAddresses();
			for (auto& ip : ips) { ui::text(ip, x + 20 * s, y, 26 * s, ui::kText); y += 32 * s; }
			ui::text("Over the internet: forward the UDP port on your router,", x, y + 8 * s, 20 * s, ui::kTextDim);
			ui::text("or use a VPN like Tailscale / ZeroTier / WireGuard.", x, y + 34 * s, 20 * s, ui::kTextDim);
			y += 84 * s;
		}
		bool opening = pending_ == Pending::Host || session_.active();
		if (ui::button({ x, y, w * 0.6f, 66 * s }, opening ? "Opening..." : "Create Lobby", !opening)) {
			int port = std::atoi(portText_.c_str());
			cfg.port = port > 0 && port <= 65535 ? port : 27420;
			cfg.save(kSettingsPath);
			startHosting(cfg.hostOnline);
			if (screen_ != Screen::HostMenu) return;
		}
		if (ui::button({ x + w * 0.64f, y, w * 0.36f, 66 * s }, "Back") || ui::back()) openScreen(Screen::MainMenu);
		if (opening) ui::text(pending_ == Pending::Host ? "Looking for a relay server..." : "Asking the relay for a room...", x, y + 84 * s, 22 * s, ui::kTextDim);
		else if (!joinStatus_.empty()) ui::text(joinStatus_, x, y + 84 * s, 22 * s, ui::kBad);
	}

	void Game::openJoinMenu() {
		joinStatus_.clear();
		listFetch_.start(listUrl());
		openScreen(Screen::JoinMenu);
	}

	void Game::screenJoinMenu() {
		float s = ui::s();
		int H = pe::ui::screenSize().y;
		Settings& cfg = settings();
		float x = 90 * s, y = H * 0.12f, w = 640 * s, h = 56 * s, g = 12 * s;
		ui::text("JOIN CO-OP", x, y, 70 * s, ui::kAccent, ui::Left, true);
		y += 100 * s;
		ui::textField({ x, y, w, h }, "Your name", cfg.playerName, 20); y += h + g;
		ui::textField({ x, y, w, h }, "Room code or address", joinAddress_, 64); y += h + g;
		ui::textField({ x, y, w, h }, "Password (if needed)", joinPassword_, 32); y += h + g;
		ui::textField({ x, y, w, h }, "UDP port (address only)", portText_, 5); y += h + g * 2;
		bool connecting = pending_ == Pending::Join || (session_.active() && !session_.partnerConnected());
		if (ui::button({ x, y, w * 0.6f, 66 * s }, connecting ? "Connecting..." : "Join", !connecting && !joinAddress_.empty())) {
			int port = std::atoi(portText_.c_str());
			cfg.port = port > 0 && port <= 65535 ? port : 27420;
			cfg.lastJoinAddress = joinAddress_;
			cfg.save(kSettingsPath);
			startJoin(joinAddress_);
		}
		if (ui::button({ x + w * 0.64f, y, w * 0.36f, 66 * s }, "Back") || ui::back()) { openScreen(Screen::MainMenu); return; }
		if (!joinStatus_.empty()) ui::text(joinStatus_, x, y + 84 * s, 22 * s, connecting ? ui::kTextDim : ui::kBad);

		// --- Open rooms ---
		const float lx = x + w + 60 * s;
		pe::Rect p = { lx, H * 0.12f, std::min(960 * s, pe::ui::screenSize().x - lx - 50 * s), 640 * s };
		ui::panel(p, ui::kBg);
		ui::text("ONLINE RALLIES", p.x + 24 * s, p.y + 20 * s, 30 * s, ui::kAccent, ui::Left, true);
		const int perPage = 7;
		const int pages = std::max(1, ((int)games_.size() + perPage - 1) / perPage);
		listPage_ = std::clamp(listPage_, 0, pages - 1);
		const float rx = p.x + 24 * s, rw = p.width - 48 * s;
		float ry = p.y + 76 * s;
		if (listFetch_.busy()) ui::text("Looking for open rallies...", rx, ry, 22 * s, ui::kTextDim);
		else if (!listStatus_.empty()) ui::text(listStatus_, rx, ry, 22 * s, ui::kBad);
		else if (games_.empty()) ui::text("Nobody is waiting for a partner right now.", rx, ry, 22 * s, ui::kTextDim);
		else for (int k = listPage_ * perPage; k < (int)games_.size() && k < (listPage_ + 1) * perPage; ++k) {
			const serverList::Entry e = games_[k];
			bool sameBuild = e.protocol == kProtocolVersion, full = e.players >= std::max(1, e.maxPlayers);
			std::string note = !sameBuild ? "other version " + e.version : full ? "full, " + e.where : e.hasPassword ? "password" : e.where;
			if (ui::button({ rx, ry, rw, 56 * s }, e.name + "   (" + note + ")", sameBuild && !full && !connecting)) {
				if (e.hasPassword && joinPassword_.empty()) joinStatus_ = "That rally needs a password: type it above first.";
				else joinRoom(e.host, e.port, e.room);
			}
			ry += 64 * s;
		}
		const float bw = (rw - 24 * s) / 3, by = p.y + p.height - 70 * s;
		if (ui::button({ rx, by, bw, 50 * s }, "Refresh", !listFetch_.busy())) listFetch_.start(listUrl());
		if (ui::button({ rx + bw + 12 * s, by, bw, 50 * s }, "Previous", listPage_ > 0)) --listPage_;
		if (ui::button({ rx + 2 * (bw + 12 * s), by, bw, 50 * s }, "Next", listPage_ + 1 < pages)) ++listPage_;
	}

	// The lobby's lines on how to reach this host.
	void Game::drawJoinHelp(float x, float y) {
		float s = ui::s();
		if (!relayLost_.empty()) {
			ui::text(relayLost_, x, y, 22 * s, ui::kBad);
			ui::text("Nobody can join any more: leave and host again.", x, y + 30 * s, 22 * s, ui::kTextDim);
		}
		else if (session_.relayed()) {
			ui::text("Room code: " + pe::relay::prettyCode(session_.roomCode()), x, y, 40 * s, ui::kAccent);
			std::string hint = settings().listOnline ? "Also in Online rallies" : "Unlisted: only people you tell the code";
			ui::text(hint + (hostPassword_.empty() ? "." : ". Password needed."), x, y + 50 * s, 22 * s, ui::kTextDim);
		}
		else {
			static std::vector<std::string> ips = Session::localAddresses();
			std::string tip = "Waiting for partner. Share: ";
			for (size_t i = 0; i < ips.size() && i < 2; ++i) tip += (i ? ", " : "") + ips[i];
			ui::text(tip + " port " + std::to_string(session_.port()), x, y, 22 * s, ui::kTextDim);
		}
	}
}
