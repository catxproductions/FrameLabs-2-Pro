#pragma once
#include <string>

namespace framelabs::updater {
enum class State { Idle, Checking, UpToDate, Available, Downloading, ReadyToInstall, Failed };
struct Status {
    State state = State::Idle;
    std::string currentVersion;
    std::string latestVersion;
    std::string message = "FLUS is ready";
};
void startCheck();
void startDownload();
Status getStatus();
bool installAndRestart();
int runUpdateHelperMode();
const char* currentVersion();
}
