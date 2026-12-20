#include "runapp.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/prctl.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstring>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <UDPTCPNetwork.h>

namespace {

const size_t MAX_OUTPUT_BUFFER_SIZE = 64 * 1024;
const size_t MAX_OUTPUT_READ_PER_CALL = 64 * 1024;

void closeFd(int& fd) {
    if (fd >= 0) {
        close(fd);
        fd = -1;
    }
}

void setNonBlocking(int fd) {
    if (fd < 0) return;
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

std::vector<std::string> splitArgs(const std::string& args) {
    std::vector<std::string> result;
    std::string current;
    char quote = 0;
    bool escaped = false;
    bool tokenStarted = false;

    for (std::string::size_type i = 0; i < args.size(); ++i) {
        char c = args[i];
        if (escaped) {
            current += c;
            escaped = false;
            tokenStarted = true;
        } else if (c == '\\' && quote != '\'') {
            escaped = true;
            tokenStarted = true;
        } else if (quote) {
            if (c == quote) quote = 0;
            else current += c;
            tokenStarted = true;
        } else if (c == '"' || c == '\'') {
            quote = c;
            tokenStarted = true;
        } else if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            if (tokenStarted) {
                result.push_back(current);
                current.clear();
                tokenStarted = false;
            }
        } else {
            current += c;
            tokenStarted = true;
        }
    }

    if (escaped) current += '\\';
    if (tokenStarted) result.push_back(current);
    return result;
}

int readFd(int& fd, char* buffer, int bufferSize) {
    if (fd < 0 || buffer == nullptr || bufferSize <= 0) return -1;

    ssize_t count;
    do {
        count = read(fd, buffer, static_cast<size_t>(bufferSize));
    } while (count < 0 && errno == EINTR);

    if (count < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) return 0;
        return -1;
    }
    if (count == 0) {
        closeFd(fd);
        return 0;
    }
    return static_cast<int>(count);
}

bool processGroupIsRunning(int processGroupId) {
    if (processGroupId <= 0) return false;
    if (kill(-processGroupId, 0) == 0) return true;
    return errno == EPERM;
}

bool markInheritedDescriptorsCloseOnExec() {
    DIR *descriptors = opendir("/proc/self/fd");
    if (descriptors == nullptr) return false;

    bool success = true;
    struct dirent *entry;
    while ((entry = readdir(descriptors)) != nullptr) {
        char *end = nullptr;
        const long descriptor = std::strtol(entry->d_name, &end, 10);
        if (end == entry->d_name || *end != '\0' || descriptor <= STDERR_FILENO) {
            continue;
        }

        int flags;
        do {
            flags = fcntl(static_cast<int>(descriptor), F_GETFD);
        } while (flags < 0 && errno == EINTR);
        if (flags < 0) {
            if (errno == EBADF) continue;
            success = false;
            break;
        }
        int result;
        do {
            result = fcntl(static_cast<int>(descriptor), F_SETFD,
                           flags | FD_CLOEXEC);
        } while (result != 0 && errno == EINTR);
        if (result != 0) {
            success = false;
            break;
        }
    }
    closedir(descriptors);
    return success;
}

bool processStartTime(int processId, unsigned long long& startTime) {
    if (processId <= 0) return false;
    std::ifstream input(("/proc/" + std::to_string(processId) + "/stat").c_str());
    std::string statLine;
    if (!input.is_open() || !std::getline(input, statLine)) return false;

    const std::string::size_type commEnd = statLine.rfind(')');
    if (commEnd == std::string::npos || commEnd + 2 >= statLine.size()) return false;
    std::istringstream fields(statLine.substr(commEnd + 2));
    std::string field;
    // Field 22 in /proc/<pid>/stat is the process start time.
    for (int fieldNumber = 3; fieldNumber <= 22; ++fieldNumber) {
        if (!(fields >> field)) return false;
        if (fieldNumber == 3 && (field == "Z" || field == "X")) return false;
        if (fieldNumber == 22) {
            char *end = nullptr;
            errno = 0;
            const unsigned long long value = std::strtoull(field.c_str(), &end, 10);
            if (errno != 0 || end == field.c_str() || *end != '\0') return false;
            startTime = value;
        }
    }
    return true;
}

bool writePersistentState(const std::string& path, int processId) {
    unsigned long long startTime = 0;
    if (path.empty() || !processStartTime(processId, startTime)) return false;

    const std::string temporaryPath =
        path + ".tmp." + std::to_string(static_cast<long long>(getpid()));
    const int fd = open(temporaryPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return false;

    const std::string state = std::to_string(processId) + " " +
        std::to_string(processId) + " " + std::to_string(startTime) + "\n";
    size_t written = 0;
    while (written < state.size()) {
        const ssize_t count = write(fd, state.data() + written, state.size() - written);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            close(fd);
            unlink(temporaryPath.c_str());
            return false;
        }
        written += static_cast<size_t>(count);
    }
    bool saved = fsync(fd) == 0;
    if (close(fd) != 0) saved = false;
    if (saved && rename(temporaryPath.c_str(), path.c_str()) != 0) saved = false;
    if (!saved) unlink(temporaryPath.c_str());
    return saved;
}

bool readPersistentState(const std::string& path, int& processId,
                         int& processGroupId) {
    std::ifstream input(path.c_str());
    int savedPid = -1;
    int savedGroup = -1;
    unsigned long long savedStartTime = 0;
    std::string extra;
    if (!(input >> savedPid >> savedGroup >> savedStartTime) ||
        (input >> extra) || savedPid <= 0 || savedGroup != savedPid) {
        return false;
    }

    unsigned long long currentStartTime = 0;
    if (!processStartTime(savedPid, currentStartTime) ||
        currentStartTime != savedStartTime ||
        !processGroupIsRunning(savedGroup)) {
        return false;
    }
    processId = savedPid;
    processGroupId = savedGroup;
    return true;
}

bool appendOutput(Buffer& output, const char* data, size_t length) {
    if (length > MAX_OUTPUT_BUFFER_SIZE) {
        data += length - MAX_OUTPUT_BUFFER_SIZE;
        length = MAX_OUTPUT_BUFFER_SIZE;
    }

    const size_t currentSize = output.getSize();
    if (currentSize + length > MAX_OUTPUT_BUFFER_SIZE) {
        output.removeFront(currentSize + length - MAX_OUTPUT_BUFFER_SIZE);
    }

    const size_t offset = output.getSize();
    char* destination = output.getWriteBuffer(offset, length);
    if (destination == nullptr) return false;
    std::memcpy(destination, data, length);
    return true;
}

} // namespace

std::string PersistentProcessStatePath(const std::string& dataDirectory,
                                       const std::string& key) {
    // Keep state filenames short even for long configured VM and plug names.
    static const char hex[] = "0123456789abcdef";
    uint64_t firstHash = UINT64_C(14695981039346656037);
    uint64_t secondHash = UINT64_C(7809847782465536322);
    for (std::string::const_iterator character = key.begin();
         character != key.end(); ++character) {
        const unsigned char value = static_cast<unsigned char>(*character);
        firstHash = (firstHash ^ value) * UINT64_C(1099511628211);
        secondHash = (secondHash ^ value) * UINT64_C(14029467366897019727);
    }
    std::string filename = dataDirectory + "/process-";
    for (int shift = 60; shift >= 0; shift -= 4) {
        filename += hex[(firstHash >> shift) & 0x0f];
    }
    for (int shift = 60; shift >= 0; shift -= 4) {
        filename += hex[(secondHash >> shift) & 0x0f];
    }
    return filename + ".state";
}

RunApp::RunApp()
    : stdoutBuffer(0),
      stderrBuffer(0),
      pid(-1),
      processGroupId(-1),
      exitCode(-1),
      fd_stdin(-1),
      fd_stdout(-1),
      fd_stderr(-1) {
}

RunApp::~RunApp() {
    if (IsPersistent()) Detach();
    else Kill();
}

bool RunApp::Run(const std::string& appPath, const std::string& args) {
    return RunInternal(appPath, args, "");
}

bool RunApp::RunPersistent(const std::string& appPath, const std::string& args,
                           const std::string& statePath) {
    if (statePath.empty()) return false;
    return RunInternal(appPath, args, statePath);
}

bool RunApp::RunInternal(const std::string& appPath, const std::string& args,
                         const std::string& statePath) {
    if (appPath.empty()) return false;
    if (IsRunning()) Kill();
    if (!markInheritedDescriptorsCloseOnExec()) return false;

    debug ("Starting App: %s StatePath: %s Arguments: %s", appPath.c_str(), statePath.c_str(), args.c_str());

    closeFd(fd_stdin);
    closeFd(fd_stdout);
    closeFd(fd_stderr);
    pid = -1;
    exitCode = -1;
    stdoutBuffer.resize(0);
    stderrBuffer.resize(0);

    int stdinPipe[2] = {-1, -1};
    int stdoutPipe[2] = {-1, -1};
    int stderrPipe[2] = {-1, -1};
    int launchPipe[2] = {-1, -1};
    if (statePath.empty() &&
        (pipe(stdinPipe) != 0 ||
         pipe(stdoutPipe) != 0 ||
         pipe(stderrPipe) != 0)) {
        closeFd(stdinPipe[0]); closeFd(stdinPipe[1]);
        closeFd(stdoutPipe[0]); closeFd(stdoutPipe[1]);
        closeFd(stderrPipe[0]); closeFd(stderrPipe[1]);
        return false;
    }
    if (!statePath.empty() && pipe(launchPipe) != 0) return false;

    const pid_t parentPid = getpid();
    pid_t child = fork();
    if (child < 0) {
        closeFd(stdinPipe[0]); closeFd(stdinPipe[1]);
        closeFd(stdoutPipe[0]); closeFd(stdoutPipe[1]);
        closeFd(stderrPipe[0]); closeFd(stderrPipe[1]);
        closeFd(launchPipe[0]); closeFd(launchPipe[1]);
        pid = -1;
        return false;
    }

    if (child == 0) {
        closeFd(launchPipe[1]);
        if (setpgid(0, 0) != 0) _exit(126);
        if (statePath.empty()) {
            // Nonpersistent children must not outlive a crashed GUI process.
            if (prctl(PR_SET_PDEATHSIG, SIGTERM) != 0 || getppid() != parentPid) {
                _exit(126);
            }
        }
        if (!statePath.empty()) {
            const int nullFd = open("/dev/null", O_RDWR);
            if (nullFd < 0 ||
                dup2(nullFd, STDIN_FILENO) < 0 ||
                dup2(nullFd, STDOUT_FILENO) < 0 ||
                dup2(nullFd, STDERR_FILENO) < 0) {
                _exit(127);
            }
            if (nullFd > STDERR_FILENO) close(nullFd);
            char launchSignal = 0;
            ssize_t launchResult;
            do {
                launchResult = read(launchPipe[0], &launchSignal, 1);
            } while (launchResult < 0 && errno == EINTR);
            closeFd(launchPipe[0]);
            if (launchResult != 1 || launchSignal != 1) _exit(126);
        } else {
            close(stdinPipe[1]);
            close(stdoutPipe[0]);
            close(stderrPipe[0]);

            if (dup2(stdinPipe[0], STDIN_FILENO) < 0 ||
                dup2(stdoutPipe[1], STDOUT_FILENO) < 0 ||
                dup2(stderrPipe[1], STDERR_FILENO) < 0) {
                _exit(127);
            }
            close(stdinPipe[0]);
            close(stdoutPipe[1]);
            close(stderrPipe[1]);
        }

        std::vector<std::string> argStrings = splitArgs(args);
        std::vector<char*> argv;
        argv.reserve(argStrings.size() + 2);
        argv.push_back(const_cast<char*>(appPath.c_str()));
        for (std::vector<std::string>::iterator it = argStrings.begin();
             it != argStrings.end(); ++it) {
            argv.push_back(const_cast<char*>(it->c_str()));
        }
        argv.push_back(nullptr);

        execv(appPath.c_str(), &argv[0]);
        execvp(appPath.c_str(), &argv[0]);
        _exit(127);
    }

    closeFd(launchPipe[0]);
    pid = static_cast<int>(child);
    processGroupId = static_cast<int>(child);
    if (setpgid(child, child) != 0 && errno != EACCES) {
        Kill();
        closeFd(launchPipe[1]);
        return false;
    }
    if (!statePath.empty()) {
        if (!writePersistentState(statePath, pid)) {
            Kill();
            closeFd(launchPipe[1]);
            return false;
        }
        persistentStatePath = statePath;
        const char launchSignal = 1;
        ssize_t launchResult;
        do {
            launchResult = write(launchPipe[1], &launchSignal, 1);
        } while (launchResult < 0 && errno == EINTR);
        closeFd(launchPipe[1]);
        if (launchResult != 1) {
            Kill();
            return false;
        }
    } else {
        close(stdinPipe[0]);
        close(stdoutPipe[1]);
        close(stderrPipe[1]);
        fd_stdin = stdinPipe[1];
        fd_stdout = stdoutPipe[0];
        fd_stderr = stderrPipe[0];
        setNonBlocking(fd_stdout);
        setNonBlocking(fd_stderr);
    }
    return true;
}

bool RunApp::AttachPersistent(const std::string& statePath) {
    if (statePath.empty() || IsRunning()) return false;

    int attachedPid = -1;
    int attachedGroup = -1;
    if (!readPersistentState(statePath, attachedPid, attachedGroup)) {
        unlink(statePath.c_str());
        return false;
    }

    closeFd(fd_stdin);
    closeFd(fd_stdout);
    closeFd(fd_stderr);
    pid = -1;
    processGroupId = attachedGroup;
    persistentStatePath = statePath;
    exitCode = -1;
    return true;
}

void RunApp::Detach() {
    if (!IsPersistent()) return;
    closeFd(fd_stdin);
    closeFd(fd_stdout);
    closeFd(fd_stderr);
    pid = -1;
    processGroupId = -1;
    persistentStatePath.clear();
}

void RunApp::RemovePersistentState() {
    if (!persistentStatePath.empty()) {
        unlink(persistentStatePath.c_str());
        persistentStatePath.clear();
    }
}

void RunApp::Kill() {
    if (processGroupId > 0) {
        kill(-processGroupId, SIGKILL);
    } else if (pid > 0) {
        kill(pid, SIGKILL);
    }
    if (pid > 0) {
        int status = 0;
        pid_t result;
        do {
            result = waitpid(pid, &status, 0);
        } while (result < 0 && errno == EINTR);
        if (result == pid) {
            if (WIFEXITED(status)) exitCode = WEXITSTATUS(status);
            else if (WIFSIGNALED(status)) exitCode = 128 + WTERMSIG(status);
        }
    }
    char buffer[4096];
    size_t bytesRead = 0;
    int count = 0;
    while (bytesRead < MAX_OUTPUT_READ_PER_CALL &&
           (count = ReadStdOut(buffer, sizeof(buffer))) > 0) {
        bytesRead += static_cast<size_t>(count);
    }
    bytesRead = 0;
    while (bytesRead < MAX_OUTPUT_READ_PER_CALL &&
           (count = ReadStdErr(buffer, sizeof(buffer))) > 0) {
        bytesRead += static_cast<size_t>(count);
    }
    pid = -1;
    processGroupId = -1;
    RemovePersistentState();
    closeFd(fd_stdin);
    closeFd(fd_stdout);
    closeFd(fd_stderr);
}

void RunApp::Terminate() {
    if (processGroupId > 0) kill(-processGroupId, SIGTERM);
    else if (pid > 0) kill(pid, SIGTERM);
    closeFd(fd_stdin);
    RemovePersistentState();
}

bool RunApp::Terminate(int timeoutSeconds) {
    if (!IsRunning()) return true;
    const int processId = processGroupId > 0 ? -processGroupId : pid;
    if (kill(processId, SIGTERM) != 0 && errno != ESRCH) return false;
    closeFd(fd_stdin);

    const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() +
        std::chrono::seconds(timeoutSeconds > 0 ? timeoutSeconds : 0);
    while (IsRunning() && std::chrono::steady_clock::now() < deadline) {
        usleep(10000);
    }

    if (IsRunning()) Kill();
    return !IsRunning();
}

bool RunApp::IsRunning() {
    if (pid < 0) {
        if (processGroupIsRunning(processGroupId)) return true;
        processGroupId = -1;
        closeFd(fd_stdin);
        RemovePersistentState();
        return false;
    }

    int status = 0;
    pid_t result;
    do {
        result = waitpid(pid, &status, WNOHANG);
    } while (result < 0 && errno == EINTR);

    if (result == 0) return true;
    if (result == pid) {
        if (WIFEXITED(status)) exitCode = WEXITSTATUS(status);
        else if (WIFSIGNALED(status)) exitCode = 128 + WTERMSIG(status);
        pid = -1;
        closeFd(fd_stdin);
        if (processGroupIsRunning(processGroupId)) return true;
        processGroupId = -1;
        RemovePersistentState();
        return false;
    }
    if (result < 0 && errno == ECHILD) {
        pid = -1;
        closeFd(fd_stdin);
        if (processGroupIsRunning(processGroupId)) return true;
        processGroupId = -1;
        RemovePersistentState();
        return false;
    }
    return true;
}

int RunApp::GetExitCode() {
    IsRunning();
    return exitCode;
}

int RunApp::ReadStdOut(char* buffer, int bufferSize) {
    const int count = readFd(fd_stdout, buffer, bufferSize);
    if (count > 0) {
        if (!appendOutput(stdoutBuffer, buffer, static_cast<size_t>(count))) return -1;
    }
    return count;
}

int RunApp::ReadStdErr(char* buffer, int bufferSize) {
    const int count = readFd(fd_stderr, buffer, bufferSize);
    if (count > 0) {
        if (!appendOutput(stderrBuffer, buffer, static_cast<size_t>(count))) return -1;
    }
    return count;
}

int RunApp::WriteStdIn(const char* buffer, int bufferSize) {
    if (fd_stdin < 0 || buffer == nullptr || bufferSize <= 0) return -1;
    if (!IsRunning()) return -1;

    ssize_t count;
    do {
        count = write(fd_stdin, buffer, static_cast<size_t>(bufferSize));
    } while (count < 0 && errno == EINTR);

    if (count < 0) {
        if (errno == EPIPE) closeFd(fd_stdin);
        return -1;
    }
    return static_cast<int>(count);
};


Buffer RunApp::GetStdOutBuffer() {
    char buffer[4096];
    size_t bytesRead = 0;
    int count = 0;
    while (bytesRead < MAX_OUTPUT_READ_PER_CALL &&
           (count = ReadStdOut(buffer, sizeof(buffer))) > 0) {
        bytesRead += static_cast<size_t>(count);
    }
    return stdoutBuffer;
};


Buffer RunApp::GetStdErrBuffer() {
    char buffer[4096];
    size_t bytesRead = 0;
    int count = 0;
    while (bytesRead < MAX_OUTPUT_READ_PER_CALL &&
           (count = ReadStdErr(buffer, sizeof(buffer))) > 0) {
        bytesRead += static_cast<size_t>(count);
    }
    return stderrBuffer;
};

