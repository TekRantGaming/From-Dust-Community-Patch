#pragma once
// Updates (update.cpp): at every start the patch asks GitHub for its latest release; when that is
// newer, the update page (drawn by settings.cpp) offers it once the main menu is up.

enum UpdateState { UPD_IDLE, UPD_CHECKING, UPD_AVAILABLE, UPD_DOWNLOADING, UPD_INSTALLING, UPD_READY, UPD_FAILED, UPD_CURRENT };
struct UpdateStatus {
    int state;
    char version[24];                    // the new version, "1.0.3"
    char current[24];                    // this one
    char notes[5][164];                  // the release's first points, as plain text
    int nNotes;
    float progress;                      // 0 to 1 while downloading
    char error[160];
};

void UpdateWaitForOld();                 // DllMain, first: after a restart, waits for the old game to close
void UpdateInit();                       // DllMain: removes what the last update left, starts the check
void UpdateStatusGet(UpdateStatus* out);
void UpdateInstall();                    // download and install (UPD_AVAILABLE or UPD_FAILED)
void UpdateSkip();                       // not this version again ([General] SkipVersion)
void UpdateRestart();                    // starts the game again, then closes this one
void UpdateMainMenu();                   // menu.cpp: the main menu is being shown
DWORD UpdateMainMenuAt();                // GetTickCount of that, 0 before
