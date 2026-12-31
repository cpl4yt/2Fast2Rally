#pragma once
// Finding games online: one GET of the website's list, which names the relays
// a player can host through and the rooms open on them. Everything here is
// untrusted input or network work off the game thread; nothing touches Game.
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace rally::serverList {
	constexpr const char* kDefaultListUrl = "https://interactive.clkairos.com/api/servers";
	constexpr const char* kGameId = "2fast2rally";         // also the relay room tag: other games' codes are refused
	constexpr uint16_t kRelayPort = 9960;
	constexpr size_t kMaxResponse = 256 * 1024;            // the list is a few KB; anything bigger is hostile or broken
	constexpr size_t kMaxEntries = 200;

	struct Entry {
		std::string name, where, version;   // where: "In the lobby" or the stage being driven
		std::string room;                   // the join code
		std::string host;                   // the relay carrying it
		int port = 0, players = 0, maxPlayers = 0;
		uint32_t protocol = 0;
		bool hasPassword = false;
	};
	struct Relay { std::string host; int port = 0; };

	// Control characters stripped, trimmed, at most maxLen bytes (never cut inside a UTF-8 sequence).
	std::string sanitizeText(const std::string& s, size_t maxLen);
	// An IPv4 literal or an RFC 1123 hostname: no ports, schemes, paths or spaces.
	bool validHost(const std::string& h);
	// "host" or "host:port" (kRelayPort when no port). False if either half is bad.
	bool parseEndpoint(const std::string& text, Relay& out);
	// https:// always; http:// only to 127.0.0.1 / localhost (tests).
	bool validListUrl(const std::string& url);
	// Parses {"servers":[...], "relays":[...]}, dropping any entry that fails validation. False if the body isn't a list at all.
	bool parseList(const std::string& body, std::vector<Entry>& out, std::vector<Relay>& relays);
	// Compares in time that depends only on the lengths, not on where the texts differ.
	bool constantTimeEqual(const std::string& a, const std::string& b);

	// One GET of the list on a background thread. Poll from the game thread.
	class Fetcher {
	public:
		void start(const std::string& listUrl);
		bool busy() const;
		// True once per finished fetch; ok=false carries a short reason in `err`.
		bool take(std::vector<Entry>& out, std::vector<Relay>& relays, std::string& err, bool& ok);
	private:
		struct State {
			std::mutex m;
			bool running = false, done = false, ok = false;
			std::vector<Entry> entries;
			std::vector<Relay> relays;
			std::string err;
		};
		std::shared_ptr<State> st_ = std::make_shared<State>();
	};
}
