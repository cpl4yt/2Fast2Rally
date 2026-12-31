#include "game/game.h"
#include <cstring>
#include <cstdlib>
#include <string>

// Command line (mostly for testing):
//   --selftest            AI drives --stage N with --car M, logs + screenshots, exits
//   --film                (with --selftest) many screenshots of the start, jumps, crowds and finish
//   --menushot            screenshot the main menu and exit
//   --nettest-host        automated co-op host (AI driver) on 127.0.0.1
//   --nettest-join        automated co-op navigator joining 127.0.0.1
//   --online [--unlisted] --nettest-host through a relay: the log has the room code
//   --join CODE|ADDRESS   what --nettest-join joins
//   --password P          the host's join password / the one to join with
//   --relay-address H[:P] --list-url U   another relay / server list (also in the normal game)
//   --stage N --car N --weather N --time N --limit SECONDS --shots PREFIX
//   --arcade [--difficulty 0-2]  (with --selftest) an arcade run; --wild slides and hugs the verge, --idle leaves the car standing
//   --damage N            start the stage with the car N% bent
//   --effects 0|1         HDR and bloom off or on
//   --hidden              no window and no sound (with any of the above)
//   --genstages           regenerate the default stage layouts
int main(int argc, char** argv) {
	rally::AutoOptions opts;
	for (int i = 1; i < argc; ++i) {
		std::string a = argv[i];
		auto next = [&](int def) { return (i + 1 < argc) ? std::atoi(argv[++i]) : def; };
		if (a == "--selftest") opts.selfTest = true;
		else if (a == "--bench") opts.selfTest = opts.bench = true;
		else if (a == "--quality") opts.quality = next(1);
		else if (a == "--effects") opts.effects = next(1);
		else if (a == "--film") opts.film = true;
		else if (a == "--menushot") opts.menuShot = true;
		else if (a == "--nettest-host") opts.netHost = true;
		else if (a == "--nettest-join") opts.netJoin = true;
		else if (a == "--online") opts.online = true;
		else if (a == "--unlisted") opts.unlisted = true;
		else if (a == "--join" && i + 1 < argc) opts.joinTarget = argv[++i];
		else if (a == "--password" && i + 1 < argc) opts.password = argv[++i];
		else if (a == "--relay-address" && i + 1 < argc) opts.relayAddress = argv[++i];
		else if (a == "--list-url" && i + 1 < argc) opts.listUrl = argv[++i];
		else if (a == "--ai") opts.aiDriver = true;
		else if (a == "--navigator") opts.asNavigator = true;
		else if (a == "--screens") opts.screens = true;
		else if (a == "--rally") opts.rally = true;
		else if (a == "--htest") opts.hTest = true;
		else if (a == "--carshots") opts.carShots = true;
		else if (a == "--gallery") opts.gallery = true;
		else if (a == "--hidden") opts.hidden = true;
		else if (a == "--hires") opts.hires = true;
		else if (a == "--part") { opts.galleryPart = next(0); opts.galleryParts = (i + 1 < argc) ? std::atoi(argv[++i]) : 1; }
		else if (a == "--genstages") opts.genStages = true;
		else if (a == "--audiodump") opts.audioDump = true;
		else if (a == "--career") opts.career = true;
		else if (a == "--arcade") opts.arcade = true;
		else if (a == "--difficulty") opts.difficulty = next(1);
		else if (a == "--wild") opts.wild = true;
		else if (a == "--idle") opts.idle = true;
		else if (a == "--garageshots") opts.garageShots = true;
		else if (a == "--stage") opts.stage = next(0);
		else if (a == "--car") opts.car = next(0);
		else if (a == "--weather") opts.weather = next(0);
		else if (a == "--time") opts.timeOfDay = next(0);
		else if (a == "--limit") opts.timeLimit = (float)next(400);
		else if (a == "--damage") opts.damagePercent = next(100);
		else if (a == "--navview") opts.navView = next(0);
		else if (a == "--shots" && i + 1 < argc) opts.shotPrefix = argv[++i];
	}

	return rally::Game(opts).run();
}
