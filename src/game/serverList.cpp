#include "game/serverList.h"
#include <pe/net/httpClient.h>
#include <pe/net/relayProtocol.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdlib>
#include <thread>

namespace rally::serverList {
	namespace {
		bool isDigits(const std::string& s) {
			return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return c >= '0' && c <= '9'; });
		}
		bool validIPv4(const std::string& h) {
			int parts = 0;
			size_t i = 0;
			while (i <= h.size()) {
				size_t dot = h.find('.', i);
				std::string p = h.substr(i, dot == std::string::npos ? std::string::npos : dot - i);
				if (!isDigits(p) || p.size() > 3 || std::atoi(p.c_str()) > 255) return false;
				++parts;
				if (dot == std::string::npos) break;
				i = dot + 1;
			}
			return parts == 4;
		}
		std::string urlHostOf(const std::string& url, size_t schemeLen) {
			size_t end = url.find_first_of(":/?#", schemeLen);
			return url.substr(schemeLen, end == std::string::npos ? std::string::npos : end - schemeLen);
		}
		// A JSON value that must be a string, else "".
		std::string strOf(const nlohmann::json& j, const char* key, size_t maxLen) {
			auto it = j.find(key);
			return it != j.end() && it->is_string() ? sanitizeText(it->get<std::string>(), maxLen) : std::string();
		}
		// A JSON number that must be an integer in range, else def.
		long long intOf(const nlohmann::json& j, const char* key, long long lo, long long hi, long long def) {
			auto it = j.find(key);
			if (it == j.end() || !it->is_number_integer()) return def;
			return std::clamp<long long>(it->get<long long>(), lo, hi);
		}
	}

	std::string sanitizeText(const std::string& s, size_t maxLen) {
		std::string o;
		o.reserve(std::min(s.size(), maxLen));
		for (unsigned char c : s) {
			if (c < 0x20 || c == 0x7F) continue;
			o += (char)c;
		}
		size_t b = o.find_first_not_of(' ');
		if (b == std::string::npos) return std::string();
		o.erase(0, b);
		o.erase(o.find_last_not_of(' ') + 1);
		if (o.size() > maxLen) {
			size_t cut = maxLen;
			while (cut > 0 && ((unsigned char)o[cut] & 0xC0) == 0x80) --cut;   // don't split a multi-byte character
			o.erase(cut);
			o.erase(o.find_last_not_of(' ') + 1);
		}
		return o;
	}

	bool validHost(const std::string& h) {
		if (h.empty() || h.size() > 253) return false;
		if (validIPv4(h)) return true;
		// Not an IPv4 literal: every label must be a plain hostname label, and the last
		// one can't be all digits (resolvers would read "1.2.3" as an address).
		size_t i = 0;
		std::string last;
		while (i <= h.size()) {
			size_t dot = h.find('.', i);
			std::string l = h.substr(i, dot == std::string::npos ? std::string::npos : dot - i);
			if (l.empty() || l.size() > 63 || l.front() == '-' || l.back() == '-') return false;
			for (unsigned char c : l) {
				bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-';
				if (!ok) return false;
			}
			last = l;
			if (dot == std::string::npos) break;
			i = dot + 1;
		}
		return !isDigits(last);
	}

	bool parseEndpoint(const std::string& text, Relay& out) {
		std::string host = text;
		int port = kRelayPort;
		size_t colon = text.rfind(':');
		if (colon != std::string::npos) {
			std::string p = text.substr(colon + 1);
			if (!isDigits(p) || p.size() > 5) return false;
			port = std::atoi(p.c_str());
			host = text.substr(0, colon);
		}
		if (!validHost(host) || port < 1024 || port > 65535) return false;
		out = { host, port };
		return true;
	}

	bool validListUrl(const std::string& url) {
		if (url.size() > 512) return false;
		for (unsigned char c : url) if (c <= 0x20 || c >= 0x7F) return false;
		if (url.rfind("https://", 0) == 0) return validHost(urlHostOf(url, 8));
		if (url.rfind("http://", 0) == 0) {
			std::string h = urlHostOf(url, 7);
			return h == "127.0.0.1" || h == "localhost";   // plain HTTP only for local tests
		}
		return false;
	}

	bool parseList(const std::string& body, std::vector<Entry>& out, std::vector<Relay>& relays) {
		out.clear();
		relays.clear();
		nlohmann::json j = nlohmann::json::parse(body, nullptr, false);
		if (!j.is_object()) return false;
		auto it = j.find("servers");
		if (it == j.end() || !it->is_array()) return false;
		auto rl = j.find("relays");
		if (rl != j.end() && rl->is_array()) {
			for (const nlohmann::json& e : *rl) {
				if (relays.size() >= 8) break;
				if (!e.is_object()) continue;
				Relay r;
				r.host = strOf(e, "host", 253);
				r.port = (int)intOf(e, "port", 0, 65535, 0);
				if (validHost(r.host) && r.port >= 1024) relays.push_back(std::move(r));
			}
		}
		for (const nlohmann::json& e : *it) {
			if (out.size() >= kMaxEntries) break;
			if (!e.is_object()) continue;
			Entry s;
			s.host = strOf(e, "host", 253);
			s.port = (int)intOf(e, "port", 0, 65535, 0);
			if (!validHost(s.host) || s.port < 1024) continue;
			s.name = strOf(e, "name", 40);
			if (s.name.empty()) continue;
			// There are no dedicated servers: an entry is a room or it's nothing.
			auto room = e.find("room");
			if (room == e.end() || !room->is_string()) continue;
			s.room = pe::relay::normalizeCode(room->get<std::string>());
			if (s.room.empty()) continue;
			s.where = strOf(e, "specialty", 32);
			s.version = strOf(e, "version", 16);
			s.maxPlayers = (int)intOf(e, "maxPlayers", 0, 16, 0);
			s.players = (int)intOf(e, "players", 0, 16, 0);
			s.protocol = (uint32_t)intOf(e, "protocol", 0, 1000000, 0);
			auto pw = e.find("hasPassword");
			s.hasPassword = pw != e.end() && pw->is_boolean() && pw->get<bool>();
			out.push_back(std::move(s));
		}
		return true;
	}

	bool constantTimeEqual(const std::string& a, const std::string& b) {
		// Walk the longer length so neither the content nor (much of) the length leaks through timing.
		size_t n = std::max(a.size(), b.size());
		unsigned diff = (unsigned)(a.size() ^ b.size());
		for (size_t i = 0; i < n; ++i) {
			unsigned char x = i < a.size() ? (unsigned char)a[i] : 0;
			unsigned char y = i < b.size() ? (unsigned char)b[i] : 0;
			diff |= (unsigned)(x ^ y);
		}
		return diff == 0;
	}

	void Fetcher::start(const std::string& listUrl) {
		{
			std::lock_guard<std::mutex> lock(st_->m);
			if (st_->running) return;
			st_->running = true;
			st_->done = false;
		}
		// Detached with its own shared state: leaving the screen or quitting never waits on the network.
		std::shared_ptr<State> st = st_;
		std::string url = listUrl + (listUrl.find('?') == std::string::npos ? "?" : "&") + "game=" + kGameId;
		std::thread([st, url] {
			auto r = pe::HttpClient::getJsonCapped(url, kMaxResponse, "", 6000);
			std::vector<Entry> list;
			std::vector<Relay> relays;
			std::string err;
			bool ok = false;
			if (!r.ok) err = "Couldn't reach the server list.";
			else if (r.statusCode != 200) err = "The server list answered with an error (" + std::to_string(r.statusCode) + ").";
			else if (!parseList(r.body, list, relays)) err = "The server list sent something unreadable.";
			else ok = true;
			std::lock_guard<std::mutex> lock(st->m);
			st->entries = std::move(list);
			st->relays = std::move(relays);
			st->err = err;
			st->ok = ok;
			st->running = false;
			st->done = true;
		}).detach();
	}

	bool Fetcher::busy() const {
		std::lock_guard<std::mutex> lock(st_->m);
		return st_->running;
	}

	bool Fetcher::take(std::vector<Entry>& out, std::vector<Relay>& relays, std::string& err, bool& ok) {
		std::lock_guard<std::mutex> lock(st_->m);
		if (!st_->done) return false;
		st_->done = false;
		out = std::move(st_->entries);
		relays = std::move(st_->relays);
		err = st_->err;
		ok = st_->ok;
		return true;
	}
}
