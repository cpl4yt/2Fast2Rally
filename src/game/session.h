#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include <pe/net/networkManager.h>
#include "game/vehicle.h"

namespace rally {
	// Bump whenever a payload shape changes so mismatched builds refuse
	// each other cleanly instead of misreading packets.
	inline constexpr uint32_t kProtocolVersion = 3; // 3 = bodywork damage

	// First byte of every packet identifies the payload.
	enum class Msg : uint8_t {
		Hello = 1,        // client -> host (reliable): JSON {name, protocolVersion, password?}
		Rejected = 2,     // host -> client (reliable): reason text
		Lobby = 3,        // host -> client (reliable): JSON lobby state (roles, stage, car, ready flags)
		Ready = 4,        // client -> host (reliable): 1 byte ready flag
		LobbyRequest = 5, // client -> host (reliable): JSON {stage?, car?, swap?} - only host applies
		StartStage = 6,   // host -> client (reliable): JSON {stage, car, weather, timeOfDay, seed, resume?}
		CarState = 7,     // driver -> navigator (unreliable): binary snapshot, see session.cpp
		NoteCall = 8,     // navigator -> driver (reliable): u32 note index
		StageEvent = 9,   // driver -> navigator (reliable): JSON {kind: start|split|finish|reset|...}
		Pause = 10,       // either (reliable): 1 byte paused flag
		Chat = 11,        // either (reliable): UTF-8 text (quick messages)
		BackToLobby = 12, // host -> client (reliable): empty
		Ping = 13,        // either (unreliable): f64 send time, echoed back as Pong
		Pong = 14,
	};

	// Lobby, owned by the host and mirrored to the client.
	struct LobbyState {
		std::string hostName = "Host", clientName;
		bool clientConnected = false;
		bool driverIsHost = true;
		int stage = 0, car = 0, weather = 0, timeOfDay = 0;
		bool hostReady = false, clientReady = false;
		bool rally = false;          // run a rally event's stages back to back
		int event = 0;               // which rally event
		nlohmann::json toJson() const;
		void fromJson(const nlohmann::json& j);
	};

#pragma pack(push, 1)
	// Driver -> navigator snapshot, ~30 Hz, unreliable. Both ends run the
	// same build (protocol version is checked on join), so a packed POD is fine.
	struct CarStatePacket {
		uint32_t seq;
		double simTime;          // driver's monotonic sim clock
		float stageTime;
		float progress;
		uint8_t phase;           // RunPhase
		uint8_t paused;
		int8_t gear;
		uint8_t lightsBroken;
		float pos[3], rot[4], vel[3];
		float steerAngle, steerInput;
		float wheelOffset[4], spinRate[4], slip[4];
		uint8_t surface[4];
		uint8_t contact, handbrake, resets, splitIndex;
		float rpm, throttle, brake, boost, speed, dirt, damage;
		float penalties;
		float splitTimes[2];
		uint16_t backfireSeq, shiftSeq, impactSeq, cuts;
		float impactStrength;
		uint8_t dents[dent::Count];
	};
#pragma pack(pop)

	void packCar(const CarVisual& v, CarStatePacket& p);
	void unpackCar(const CarStatePacket& p, CarVisual& v);

	struct NetEvent {
		enum Kind { Connected, Disconnected, Rejected, Lobby, LobbyRequest, Start, CarState, NoteCall, StageEvent, Pause, BackToLobby, Chat,
			RelayReady,   // hosting online: the room is open, see Session::roomCode()
			RelayLost     // hosting online: no room, or nobody new can join any more
		} kind;
		std::string text;     // who, what was said, or why
		nlohmann::json json;
		CarStatePacket car{};
		int value = 0;
	};

	// Two players: the host and one partner. The partner connects straight to the
	// host, or (hostOnline / joinRoom) both connect out to a relay that matches
	// them by a room code, so nobody has to open a port.
	//
	// A room is open to strangers, so nothing that arrives is trusted: poll()
	// only reports messages the sender is allowed to send, with every value
	// checked and in range.
	class Session {
	public:
		// An empty password lets anyone who can reach us join.
		bool host(uint16_t port, const std::string& name, const std::string& password = "");
		bool hostOnline(const std::string& relayHost, uint16_t relayPort, const std::string& name, const std::string& password = "");
		bool join(const std::string& address, uint16_t port, const std::string& name, const std::string& password = "");
		bool joinRoom(const std::string& relayHost, uint16_t relayPort, const std::string& code, const std::string& name, const std::string& password = "");
		bool rejoin();   // the last join again
		void stop();

		bool active() const { return net_.isActive(); }
		bool isHost() const { return net_.role() == pe::NetworkManager::Role::Host; }
		bool relayed() const { return net_.relayed(); }
		bool partnerConnected() const { return partner_; }
		const std::string& partnerName() const { return partnerName_; }
		uint16_t port() const { return port_; }
		// Hosting online: the join code once the room is open, else "".
		const std::string& roomCode() const { return net_.relayCode(); }
		// Hosting online: what the online list shows. A room that is never described stays unlisted.
		void setRoomInfo(const std::string& info) { net_.setRelayInfo(info); }
		// "42 ms". Through a relay only our own half of the way can be measured.
		std::string pingText() const;

		void poll(std::vector<NetEvent>& out);

		// Host: send the partner away.
		void kickPartner(const std::string& reason);
		void sendLobby(const LobbyState& l);
		void sendLobbyRequest(const nlohmann::json& j);
		void sendStart(const nlohmann::json& j);
		void sendCarState(const CarStatePacket& p);
		void sendNoteCall(int index);
		void sendStageEvent(const nlohmann::json& j);
		void sendPause(bool paused);
		void sendBackToLobby();
		void sendChat(const std::string& text);

		// Local IPv4 addresses to show the host (so they can tell their partner).
		static std::vector<std::string> localAddresses();
		// Printable ASCII, trimmed, at most 20 characters, never empty.
		static std::string sanitizeName(const std::string& name);

	private:
		struct Waiting { uint32_t peer; double since; };
		// A token bucket: the partner can only send so much per second.
		struct Budget {
			double tokens = -1.0, at = 0.0;   // -1 = not used yet (starts full)
			bool spend(double perSecond, double burst, double now);
		};
		// How the last join was made, for rejoin().
		struct Target { bool room = false; std::string address, code, name, password; uint16_t port = 0; };

		void sendReliable(Msg t, const std::string& payload);
		void hostHello(uint32_t peer, const std::string& data, std::vector<NetEvent>& out);
		void refuse(uint32_t peer, const std::string& reason);
		void stopWaiting(uint32_t peer);
		void message(Msg type, const std::string& data, std::vector<NetEvent>& out);

		pe::NetworkManager net_;
		std::string myName_, partnerName_;
		uint16_t port_ = 0;
		bool partner_ = false;
		uint32_t partnerPeer_ = 0;             // host: 0 = none
		Target last_;
		std::string password_;                 // host: needed to join
		std::vector<double> badPasswords_;     // host: when the recent wrong guesses came in
		std::vector<Waiting> waiting_;         // host: connected, no accepted Hello yet
		Budget carBudget_, otherBudget_;       // host: what the partner sends
		bool relayReported_ = false, relayLossReported_ = false;
	};
}
