#pragma once
#include <pe/math/types.h>
#include <pe/math/color.h>
#include <pe/core/app.h>
#include <string>
#include <vector>
#include <deque>
#include <functional>
#include "core/physicsEngine.h"
#include "core/settings.h"
#include "core/audioSynth.h"
#include "game/carSpec.h"
#include "game/vehicle.h"
#include "game/stage.h"
#include "game/paceNotes.h"
#include "game/voice.h"
#include "game/sfx.h"
#include "game/career.h"
#include "game/world.h"
#include "game/carRender.h"
#include "game/particles.h"
#include "game/tyreMarks.h"
#include "game/session.h"
#include "game/leaderboard.h"

namespace rally {
	enum class Screen { MainMenu, SoloSetup, HostMenu, JoinMenu, Lobby, Settings, Leaderboard, Stage, Editor, HowToPlay, Credits, Garage };
	enum class Role : uint8_t { Driver, Navigator };
	enum class RunPhase : uint8_t { Loading, WaitingPartner, Countdown, Running, Finished };

	// Command-line driven automation (self tests, screenshots).
	struct AutoOptions {
		bool selfTest = false;        // AI drives a stage, logs, screenshots, exits
		bool menuShot = false;        // screenshot the main menu and exit
		bool netHost = false, netJoin = false; // automated co-op test pair
		bool aiDriver = false;        // AI drives in the normal game (debug)
		int stage = 0, car = 0;
		int weather = 0, timeOfDay = 0;
		float timeLimit = 400.0f;
		std::string shotPrefix = "screenshot";
		bool genStages = false;
		bool audioDump = false;
		bool career = false;         // --selftest drives a career stage (wear, prize money)
		bool garageShots = false;    // screenshot the career garage tabs and exit      // record the car-audio mix to logs/<shots>_audio.wav
		int navView = -1;             // force a navigator view (for screenshots)
		bool asNavigator = false;     // self test as the navigator (AI driver)
		bool screens = false;         // screenshot every menu screen and exit
		bool rally = false;           // self test: run the full rally
		bool hTest = false;           // self test: scripted H-pattern + clutch driver
		bool carShots = false;        // screenshot every car on the menu turntable
		bool gallery = false;         // marketing screenshots: many scenes x camera angles
		bool hidden = false;          // no window and no sound, for automated runs
		bool hires = false;           // automated runs at 1920x1080
		// Runs by itself, then exits.
		bool automated() const { return selfTest || menuShot || netHost || netJoin || screens || carShots || gallery || garageShots; }
		int galleryPart = 0, galleryParts = 1; // split the gallery across processes
	};

	struct NoteCallState {
		bool called = false;
		float callDistance = 0;  // metres before the note when called
		float callTime = 0;      // seconds before the note when called
		bool passed = false;
	};

	struct RunState {
		RunPhase phase = RunPhase::Loading;
		Role role = Role::Driver;
		bool online = false;
		bool aiCodriver = true;     // AI calls notes (solo, or partner lost)
		bool aiDriver = false;      // AI drives (navigator practice / tests)
		float countdown = 0;
		int lastBeep = -1;
		double stageTime = 0;
		double simClock = 0;
		float progress = 0;         // metres along the stage
		int hint = -1;
		float lateral = 0;
		int splitIndex = 0;
		float splitTimes[2]{};
		double penalties = 0;
		int resets = 0;
		int cuts = 0;
		double finishTime = 0;
		float finishedFor = 0;
		float offRoadTimer = 0;
		float offRoadDist = 0;      // distance driven since leaving the road
		float lostTimer = 0;
		float lastOnRoadS = 0;
		bool paused = false;
		bool partnerLost = false;
		bool partnerLoaded = false;
		bool resumeFromSnapshot = false;
		float waitTimer = 0;
		std::vector<NoteCallState> calls;
		std::deque<int> hudNotes;   // driver HUD: called, not yet passed
		int navCursor = 0;          // navigator: next note to call
		int earlyCalls = 0, goodCalls = 0, lateCalls = 0, missedCalls = 0;
		std::string message;
		float messageTimer = 0;
		pe::Color messageColor = pe::Color{};
		int rank = 0;
		bool recorded = false;
		// Audio/visual event counters (also replicated to the navigator).
		uint16_t backfireSeq = 0, shiftSeq = 0, impactSeq = 0;
		float impactStrength = 0;
	};

	class Game : public pe::App {
	public:
		explicit Game(const AutoOptions& opts);

	private:
		bool onInit() override;
		void onUpdate(float dt) override { frameDt_ = dt; }
		void onRender() override { frame(frameDt_); }
		void onShutdown() override;
		float frameDt_ = 0;

		// --- frame ---
		void frame(float dt);
		void pollNetwork();
		void handleNetEvent(const NetEvent& e);

		// --- menus (gameMenus.cpp) ---
		void drawMenuBackground(float dt);
		void screenMainMenu();
		void screenSoloSetup();
		void screenHostMenu();
		void screenJoinMenu();
		void screenLobby();
		void screenSettings();
		void screenLeaderboard();
		void openScreen(Screen s);
		void hostStartStage();
		void lobbyChanged();

		// --- stage (gameStage.cpp) ---
		bool startStage(int stageIndex, int carIndex, Weather w, TimeOfDay t, Role role, bool online, const nlohmann::json* resume = nullptr);
		void endStage();
		void stageFrame(float dt);
		void simStep(float dt);
		void driverInput(DriveInput& in, float dt);
		void aiDrive(DriveInput& in);
		void aiCodriver();
		void updateProgress();
		void resetToRoad(bool penalty, const char* why);
		void callNote(int idx, bool fromNetwork);
		void finishRun();
		void updateCamera(float dt);
		void updateAudio(float dt);
		void updateForceFeedback(float dt);
		void sendCarState();
		void receiveCarState(const CarStatePacket& p);
		const CarVisual& displayCar() const;
		void setMessage(const std::string& m, pe::Color c, float t = 2.5f);
		void drawStage3D(float dt);

		// --- HUD (gameHud.cpp) ---
		void drawHud();
		void drawDriverHud();
		void drawDashboard(const CarVisual& v, const CarSpec& spec, pe::Rect area, float s);
		bool cockpitCluster() const { return run_.role == Role::Driver && camMode_ == 3 && galleryCam_ < 0; }
		pe::RenderTarget dashRT_{};
		void drawNavigatorHud();
		void drawNoteIcon(const PaceNote& n, pe::Rect r, float alpha, bool highlight);
		void drawNoteTimeline(pe::Rect r);
		void drawPaceBook(pe::Rect r);
		void drawPauseMenu();
		void drawResults();
		void drawCountdown();
		void drawDebug();

		// --- editor (editor.cpp) ---
		void editorOpen(int stageIndex);
		void editorFrame(float dt);
		void editorRebuildPreview();

		// --- helpers ---
		void loadContent();
		void reloadCars();
		std::string stagePath(int i) const;
		void takeScreenshot(const std::string& name);
		void applyVideoSettings();

		AutoOptions auto_;
		Screen screen_ = Screen::MainMenu;
		Screen settingsReturn_ = Screen::MainMenu;

		World world_;
		Stage stage_;
		PhysicsEngine physics_;
		Vehicle car_;
		CarRenderer carRender_;
		CarRenderer menuCarRender_;
		Particles particles_;
		TyreMarks tyreMarks_;
		Voice voice_;
		Session session_;
		Leaderboard leaderboard_;
		Sfx sfx_;                   // recorded UI/cue/ambience sounds + music playlist
		// Plays a recorded stage cue (cues/<name>), or runs fallback if there isn't one.
		void cue(const char* name, const std::function<void()>& fallback = nullptr) {
			if (sfx_.has(name)) sfx_.play(name, settings().effectsVolume);
			else if (fallback) fallback();
		}
		pe::Texture logo_{};          // res/logo.png, replaces the text title if present

		std::vector<CarSpec> cars_;
		std::vector<StageDef> stageDefs_;
		std::vector<std::string> stagePaths_;
		std::vector<PaceNote> notes_;

		RunState run_;

		// Rally mode: every stage back to back, times added up.
		struct RallyState {
			bool active = false;
			int index = 0;              // current stage (0-based position in the rally)
			int count = 0;
			double total = 0;
			std::vector<double> stageTimes;
			bool recorded = false;
			int event = 0;              // index into eventNames_
			std::vector<int> stages;    // stage indices of this event, in order
			int stageAt(int i) const { return stages.empty() ? i : stages[std::clamp(i, 0, (int)stages.size() - 1)]; }
		} rally_;
		std::vector<std::string> eventNames_;          // rally events, in stage order
		std::vector<std::vector<int>> eventStages_;    // stage indices per event
		int soloEvent_ = 0;
		void startRally(int event);
		std::string rallyBoardId(int event) const;
		bool soloRally_ = false;
		void rallyRecordStage();
		void screenHowToPlay();
		void screenCredits();

		// --- Career (gameGarage.cpp) ---
		Career career_;
		bool careerMode_ = false;       // the current stage is a career stage
		float careerReward_ = 0;
		void openCareer();
		void screenGarage(float dt);
		void drawGarage3D(float dt);
		void garageEnsureAssets();
		void garageUnload();
		void garageMessage(const std::string& m, bool good);
		void careerSave();
		void careerStartStage();
		void careerStageDone(bool finished);
		int carIndexById(const std::string& id) const;
		CarRenderer garageRender_;
		std::string garageBuiltFor_;
		int garageTab_ = 0, garageCat_ = 0, garageSel_ = -1;
		int garageBolt_ = 0;            // +1 tightening / -1 loosening in progress
		bool garageBoltAll_ = false;
		float garageBoltTimer_ = 0;
		std::string garageMsg_;
		bool garageMsgGood_ = true;
		float garageMsgTimer_ = 0;
		float garageYaw_ = 0.9f, garagePitch_ = 0.35f, garageDist_ = 6.0f, garageCamDist_ = 6.0f;
		pe::Vec3 garageTarget_{ 0, 0.6f, 0 };
		std::string pendingShot_;
		bool firstRun_ = false;
		int qaStep_ = 0;
		float qaTimer_ = 0;
		int stageIndex_ = 0, carIndex_ = 0;
		Weather weather_ = Weather::Clear;
		TimeOfDay timeOfDay_ = TimeOfDay::Day;
		bool soloAsNavigator_ = false;

		// Camera
		pe::Camera cam_{};
		int camMode_ = 0;           // driver: 0 chase, 1 near chase, 2 bonnet, 3 cockpit
		int navView_ = 0;           // navigator: 0 co-driver seat, 1 chase, 2 map, 3 pace book
		pe::Vec3 camPos_{}, camLook_{};
		// In-car head movement (spring-damper on the car's acceleration + shake).
		pe::Vec3 headPrevVel_{}, headOff_{}, headVel_{}, headJitter_{};
		float headShake_ = 0;
		uint16_t headSeenImpact_ = 0;
		float fadeIn_ = 0;          // black fade over the first moment of a stage
		float camYaw_ = 0;
		bool camInit_ = false;
		bool debugOverlay_ = false;

		// Fixed-step accumulator & render interpolation of the local car.
		double accumulator_ = 0;
		CarVisual prevVisual_{}, curVisual_{};
		CarVisual renderVisual_{};

		// Navigator side: remote snapshots.
		struct Snapshot { CarStatePacket pkt; double recvTime; };
		std::deque<Snapshot> snapshots_;
		CarVisual remoteVisual_{};
		uint16_t seenBackfire_ = 0, seenShift_ = 0, seenImpact_ = 0;
		bool heardEngine_ = false;     // last engine state the audio saw (start / stall sounds)
		uint8_t heardLights_ = 0;      // broken-light bits already heard (glass)
		float stoneTimer_ = 0;         // next recorded stone hit on gravel
		float cheerCooldown_ = 0;      // between crowd cheers
		int lastGearHeard_ = 1;
		uint32_t sendSeq_ = 0;
		float sendTimer_ = 0;
		std::vector<PhysicsEngine::StaticBox> statics_;

		// Lobby / connection
		LobbyState lobby_;
		std::string joinStatus_;
		std::string hostName_, joinAddress_;
		std::string portText_;
		float connectTimer_ = 0;

		// Settings screen state
		int settingsTab_ = 0;
		int rebindAction_ = -1;      // waiting for a key/pad for this action
		int rebindKind_ = 0;         // 0 key, 1 alt key, 2 pad button, 3 axis(steer/throttle/brake)
		int rebindAxis_ = 0;

		// Leaderboard screen
		int boardStage_ = 0;

		// Menu background
		float menuSpin_ = 0;
		pe::Mesh menuGround_;
		CarVisual menuVisual_{};

		// Editor state
		struct EditorState {
			int stage = 0;
			StageDef def;
			std::string path;
			// What part of the map shows: `target` sits at `offset` on the screen.
			struct View {
				pe::Vec2 offset{}, target{};
				float zoom = 1.0f;
				pe::Vec2 toMap(pe::Vec2 screen) const { return (screen - offset) / zoom + target; }
				pe::Vec2 toScreen(pe::Vec2 map) const { return (map - target) * zoom + offset; }
			} cam2d;
			int selected = -1;
			bool dragging = false;
			bool dirty = false;
			int selectedNote = -1;
			bool showNotes = true;
			std::vector<PaceNote> previewNotes;
			Stage preview;          // samples only (no meshes) for notes/length
			std::string status;
			float statusTimer = 0;
			float closest = 1e9f;   // closest approach of the road to itself
		} ed_;

		// Self test bookkeeping
		double fpsFrames_ = 0, fpsTime_ = 0, fpsMin_ = 1e9;
		float aiStuckTimer_ = 0;
		int galleryCam_ = -1;         // cinematic camera for gallery shots (-1 = normal)
		bool hideHud_ = false;
		int galleryScene_ = 0, galleryShot_ = 0;
		bool galleryCamSet_ = false;
		void galleryStartScene();
		bool edgesConsumed_ = false;
		float aiReverse_ = 0, aiSlowTimer_ = 0;
		float ffbKick_ = 0, ffbNoise_ = 0;
		int hTestState_ = 0, hTestTarget_ = 1, hTestShifts_ = 0, hTestStalls_ = 0;
		float hTestTimer_ = 0;
		uint16_t ffbSeenImpact_ = 0;
		bool stuckShotTaken_ = false;
		float aiLastStuckS_ = -1000;
		int resetShots_ = 0;
		float autoTimer_ = 0;
		int autoShots_ = 0;
		float autoNextLog_ = 0;
		bool autoStarted_ = false;
	};
}
