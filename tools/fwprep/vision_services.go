// SPDX-License-Identifier: GPL-3.0-or-later

package main

// visionSparedLabels are jobs of visionOS 27.3 that would run here, but for nothing a wearer of
// this headset uses, and that cost memory (docs/vision/memory.md): each process has
// its private memory, about 2.6 MiB of page tables, which cannot be swapped, and its threads'
// kernel stacks. They are taken out of the job cache as visionDisabledLabels' are, which cannot
// work here at all: a client's request to one fails at once. Each entry says what goes with it, by
// the services the job offers and what starts it; the functions themselves were not tried.
//
// To put one back, delete its line: the next start makes the job cache again (pruneVisionLaunchd).
//
// Not here, although iOS on a phone does without them (launchdDisabledLabels):
//   - com.apple.triald also brings settings and models that Siri and dictation may ask for,
//   - com.apple.frauddefensed and com.apple.amsengagementd may be asked by the App Store, TV and
//     Music,
//   - com.apple.privacyaccountingd is the App Privacy Report, with which users check their apps.
var visionSparedLabels = []string{
	// The device's upkeep.
	"com.apple.mobile.softwareupdated", // system updates: the firmware is prepared by fwprep
	"com.apple.OTACrashCopier",         // crash logs of a system update
	"com.apple.mtmergeprops",           // merges the touch controller's properties: there is none
	"com.apple.accessoryupdaterd",      // firmware updates of Apple's accessories
	"com.apple.uarpd",                  // the same, the protocol to the accessory
	"com.apple.uarpassetmanagerd",      // the same, the files
	"com.apple.driverkitd",             // drivers of other makers: there is no USB or PCI here
	"com.apple.ospredictiond",          // optimised charging: Android charges the battery

	// Hardware that is not here.
	"com.apple.nfcd",                  // NFC
	"com.apple.nearbyd",               // distance to other devices by ultra wideband and Bluetooth
	"com.apple.MobileInternetSharing", // the hotspot: Android has the network

	// Developers' and Apple's connections to the device.
	"com.apple.dt.remotepairingdeviced", // Xcode over the network
	"com.apple.remoted",                 // links to a computer and to the device's other processors

	// Statistics and diagnostics for Apple.
	"com.apple.analyticsd",                          // usage statistics
	"com.apple.analyticsagent",                      // the same, the user's
	"com.apple.osanalytics.osanalyticshelper",       // crash and diagnostic reports, their upload; back in, also main.cpp's kcdata::init
	"com.apple.osanalytics.osanalyticshelper.agent", // the same, the user's
	"com.apple.symptomsd",                           // faults of the network and of power use
	"com.apple.symptomsd-diag",                      // the same, their reports
	"com.apple.rtcreportingd",                       // the quality of calls and streams
	"com.apple.milod",                               // learns places from radio signals
	"com.apple.ndoagent",                            // AppleCare offers for a new device

	// Functions between several devices or persons of one Apple Account.
	"com.apple.StatusKitAgent",   // tells others that a Focus is on
	"com.apple.sociallayerd",     // Shared with You, and highlights from Messages in apps
	"com.apple.visioncompaniond", // the iPhone's side of setting up and managing the headset
	"com.apple.biomesyncd",       // what was used on one device, on the others
	"com.apple.cmfsyncagent",     // the list of blocked contacts, on the others
	"com.apple.transparencyd",    // Contact Key Verification in Messages

	// Apple Intelligence: Apple's servers refuse this device (docs/vision/apps.md).
	"com.apple.intelligenceflowd",           // the newer Siri: requests that act in apps
	"com.apple.intelligencecontextd",        // the same, what is on the screen
	"com.apple.spotlightknowledged.updater", // its knowledge of persons and things from the user's data
}

// visionSparedActivities are single activities that a job of visionOS 27.3 has the activity scheduler (dasd) run for
// it, by the job's label. The job stays and is started when it is asked for something.
//
// A device boots once in weeks, and this headset's visionOS boots each time Pision is opened. So what an activity does
// once after each boot is done at each start here, which costs the most when it makes others start in turn.
var visionSparedActivities = map[string][]string{
	// Two minutes after each start: goes through the configurations that a school or a company has set, and starts
	// one subscriber for each kind of them, 13 in all, and about ten services that these ask. None is set here. What
	// changes later is taken up when it comes, and com.apple.remotemanagement.daily still goes through all once a day.
	"com.apple.remotemanagementd": {"com.apple.remotemanagement.on-reboot"},
}

// spareActivities takes the activities out of a job's events.
func spareActivities(job map[string]any, names []string) {
	events, _ := job["LaunchEvents"].(map[string]any)
	tasks, _ := events["com.apple.bg.system.task"].(map[string]any)
	for _, name := range names {
		delete(tasks, name)
	}
}
