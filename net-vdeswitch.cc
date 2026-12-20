#include "net-vdeswitch.h"

#include "config.h"
#include "configuration.h"

#include <cerrno>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <unistd.h>
#include <sys/stat.h>
#include <vector>

extern Configuration config;
extern std::list<VDESwitch> vdeSwitches;

namespace {

bool vdeSwitchesLoaded = false;

std::string quoteArgument(const std::string& value);
bool isSafeSshValue(const std::string& value, bool host);

std::string vdeSwitchConfigPath() {
    return config.GetDataDir() + "/vdeswitches.json";
}

std::string vdeProcessStatePath(const std::string& kind,
                                const std::string& name) {
    return PersistentProcessStatePath(config.GetDataDir(), kind + ":" + name);
}

std::string sshKeyDirectory() {
    return config.GetDataDir() + "/ssh";
}

std::string sshPrivateKeyPath() {
    return sshKeyDirectory() + "/id_ed25519";
}

std::string sshPublicKeyPath() {
    return sshPrivateKeyPath() + ".pub";
}

std::string sshKnownHostsPath() {
    return sshKeyDirectory() + "/known_hosts";
}

bool ensureSshKeyDirectory() {
    const std::string path = sshKeyDirectory();
    if (mkdir(path.c_str(), 0700) != 0 && errno != EEXIST) return false;

    struct stat info;
    if (lstat(path.c_str(), &info) != 0 || !S_ISDIR(info.st_mode)) return false;
    return chmod(path.c_str(), 0700) == 0;
}

bool addSshKnownHost(const std::string& host, int port,
                     const std::string& publicKey, std::string& error) {
    if (!isSafeSshValue(host, true) || host.size() > 255 ||
        port < 1 || port > 65535) {
        error = "Enter a valid SSH host and port.";
        return false;
    }

    std::string knownHost = host;
    if (knownHost.size() >= 2 && knownHost[0] == '[' &&
        knownHost[knownHost.size() - 1] == ']') {
        knownHost = knownHost.substr(1, knownHost.size() - 2);
    } else if (knownHost.find('[') != std::string::npos ||
               knownHost.find(']') != std::string::npos) {
        error = "Enter a valid SSH host.";
        return false;
    }
    if (knownHost.empty() || !isSafeSshValue(knownHost, true)) {
        error = "Enter a valid SSH host.";
        return false;
    }

    std::istringstream keyInput(publicKey);
    std::string keyType;
    std::string encodedKey;
    if (!(keyInput >> keyType >> encodedKey) ||
        keyType.size() > 64 || encodedKey.empty() || encodedKey.size() > 16384) {
        error = "Paste a valid SSH host public key.";
        return false;
    }
    for (std::string::const_iterator character = keyType.begin();
         character != keyType.end(); ++character) {
        if (!std::isalnum(static_cast<unsigned char>(*character)) &&
            *character != '-' && *character != '_' && *character != '@') {
            error = "Paste a valid SSH host public key.";
            return false;
        }
    }
    bool paddingStarted = false;
    int paddingCount = 0;
    for (std::string::const_iterator character = encodedKey.begin();
         character != encodedKey.end(); ++character) {
        const unsigned char byte = static_cast<unsigned char>(*character);
        if (std::isalnum(byte) || byte == '+' || byte == '/') {
            if (paddingStarted) {
                error = "Paste a valid SSH host public key.";
                return false;
            }
        } else if (byte == '=' && ++paddingCount <= 2) {
            paddingStarted = true;
        } else {
            error = "Paste a valid SSH host public key.";
            return false;
        }
    }
    if (encodedKey.size() % 4 != 0) {
        error = "Paste a valid SSH host public key.";
        return false;
    }

    if (!ensureSshKeyDirectory()) {
        error = "Could not access the SSH key directory.";
        return false;
    }

    const std::string hostToken = port == 22
        ? knownHost
        : "[" + knownHost + "]:" + std::to_string(port);
    const std::string path = sshKnownHostsPath();
    struct stat fileInfo;
    if (lstat(path.c_str(), &fileInfo) == 0) {
        if (!S_ISREG(fileInfo.st_mode)) {
            error = "The SSH known_hosts path is not a regular file.";
            return false;
        }
    } else if (errno != ENOENT) {
        error = "Could not inspect the SSH known_hosts file.";
        return false;
    }

    std::vector<std::string> retainedLines;
    std::ifstream existing(path.c_str());
    if (existing.is_open()) {
        std::string line;
        while (std::getline(existing, line)) {
            std::istringstream fields(line);
            std::string existingHost;
            fields >> existingHost;
            if (existingHost != hostToken) retainedLines.push_back(line);
        }
        if (existing.bad()) {
            error = "Could not read the SSH known_hosts file.";
            return false;
        }
    }

    std::string contents;
    for (std::vector<std::string>::const_iterator line = retainedLines.begin();
         line != retainedLines.end(); ++line) {
        contents += *line + "\n";
    }
    contents += hostToken + " " + keyType + " " + encodedKey + "\n";

    std::string temporaryPath = path + ".tmp.XXXXXX";
    std::vector<char> temporaryName(temporaryPath.begin(), temporaryPath.end());
    temporaryName.push_back('\0');
    const int fd = mkstemp(&temporaryName[0]);
    if (fd < 0) {
        error = "Could not create the SSH known_hosts file.";
        return false;
    }

    bool written = fchmod(fd, 0600) == 0;
    std::string::size_type offset = 0;
    while (written && offset < contents.size()) {
        const ssize_t count = write(fd, contents.data() + offset,
                                    contents.size() - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            written = false;
            break;
        }
        offset += static_cast<std::string::size_type>(count);
    }
    if (close(fd) != 0) written = false;
    const std::string temporaryFile(&temporaryName[0]);
    if (!written || rename(temporaryFile.c_str(), path.c_str()) != 0) {
        std::remove(temporaryFile.c_str());
        error = "Could not save the SSH known_hosts file.";
        return false;
    }
    return true;
}

bool fetchSshHostKey(const std::string& host, int port,
                     std::string& publicKey, std::string& error) {
    publicKey.clear();
    if (!isSafeSshValue(host, true) || host.size() > 255 ||
        port < 1 || port > 65535) {
        error = "Enter a valid SSH host and port.";
        return false;
    }

    std::string scanHost = host;
    if (scanHost.size() >= 2 && scanHost[0] == '[' &&
        scanHost[scanHost.size() - 1] == ']') {
        scanHost = scanHost.substr(1, scanHost.size() - 2);
    } else if (scanHost.find('[') != std::string::npos ||
               scanHost.find(']') != std::string::npos) {
        error = "Enter a valid SSH host.";
        return false;
    }
    if (scanHost.empty() || !isSafeSshValue(scanHost, true)) {
        error = "Enter a valid SSH host.";
        return false;
    }

    RunApp keyScanner;
    const std::string arguments =
        "-T 5 -p " + std::to_string(port) +
        " -t ed25519 " + quoteArgument(scanHost);
    if (!keyScanner.Run("ssh-keyscan", arguments)) {
        error = "Could not start ssh-keyscan.";
        return false;
    }

    const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (keyScanner.IsRunning() &&
           std::chrono::steady_clock::now() < deadline) {
        keyScanner.GetStdOutBuffer();
        keyScanner.GetStdErrBuffer();
        usleep(10000);
    }
    if (keyScanner.IsRunning()) {
        keyScanner.Terminate(1);
        error = "Timed out while fetching the SSH host key.";
        return false;
    }

    Buffer output = keyScanner.GetStdOutBuffer();
    if (keyScanner.GetExitCode() != 0) {
        error = "Could not fetch an ED25519 host key. Check that the host is reachable and ssh-keyscan is installed.";
        return false;
    }
    if (output.getSize() == 0) {
        error = "No ED25519 host key was returned. Check the host and SSH port.";
        return false;
    }

    const std::string scannedKeys(output.getData(), output.getSize());
    std::istringstream lines(scannedKeys);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream fields(line);
        std::string scannedHost;
        std::string keyType;
        std::string encodedKey;
        if (!(fields >> scannedHost >> keyType >> encodedKey) ||
            keyType != "ssh-ed25519") continue;
        const std::string candidate = keyType + " " + encodedKey;
        if (!publicKey.empty() && publicKey != candidate) {
            publicKey.clear();
            error = "The host returned multiple different ED25519 keys. Fetch by IP or add a verified key manually.";
            return false;
        }
        publicKey = candidate;
    }
    if (publicKey.empty()) {
        error = "No ED25519 host key was returned. Check the host and SSH port.";
        return false;
    }
    return true;
}

bool readSshPublicKey(std::string& publicKey) {
    publicKey.clear();
    if (access(sshPrivateKeyPath().c_str(), R_OK) != 0) return false;
    std::ifstream input(sshPublicKeyPath().c_str());
    if (!input.is_open()) return false;
    std::getline(input, publicKey);
    return !publicKey.empty();
}

bool createSshKeyPair() {
    if (!ensureSshKeyDirectory()) return false;

    const std::string privateKey = sshPrivateKeyPath();
    const std::string publicKey = sshPublicKeyPath();
    if (access(privateKey.c_str(), F_OK) == 0 ||
        access(publicKey.c_str(), F_OK) == 0) return false;

    RunApp keyGenerator;
    const std::string arguments =
        "-q -t ed25519 -N \"\" -C QEmuWebGui -f " + quoteArgument(privateKey);
    if (!keyGenerator.Run("ssh-keygen", arguments)) return false;

    const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (keyGenerator.IsRunning() &&
           std::chrono::steady_clock::now() < deadline) {
        usleep(10000);
    }
    if (keyGenerator.IsRunning()) {
        keyGenerator.Terminate(config.GetTerminateTimeout());
        std::remove(privateKey.c_str());
        std::remove(publicKey.c_str());
        return false;
    }
    if (keyGenerator.GetExitCode() != 0 ||
        chmod(privateKey.c_str(), 0600) != 0) {
        std::remove(privateKey.c_str());
        std::remove(publicKey.c_str());
        return false;
    }
    return true;
}

bool hasArray(JSONParse *json, const std::string& arrayName) {
    const std::list<JSONElement> elements = json->GetElements();
    for (std::list<JSONElement>::const_iterator element = elements.begin();
         element != elements.end(); ++element) {
        if (element->name == arrayName && element->type == JSON_T_ARRAY) return true;
    }
    return false;
}

bool parseSwitches(JSONParse *json, std::list<VDESwitch>& switches) {
    if (json == nullptr || !hasArray(json, "switches")) return false;

    std::list<VDESwitch> loaded;
    std::list<std::string> names;
    JSONParse switchConfig;
    for (int index = 0;
         json->GetObjectIdx("switches", index, &switchConfig); ++index) {
        VDESwitch networkSwitch;
        if (!networkSwitch.LoadConfig(&switchConfig)) return false;

        std::string name;
        if (!switchConfig.GetValueString("name", &name)) return false;
        for (std::list<std::string>::const_iterator existing = names.begin();
             existing != names.end(); ++existing) {
            if (*existing == name) return false;
        }
        names.push_back(name);
        loaded.push_back(networkSwitch);
    }
    switches.swap(loaded);
    return true;
}

bool saveVdeSwitches(std::list<VDESwitch>& switches) {
    JSONElement array;
    array.SetArray("switches");
    for (std::list<VDESwitch>::iterator networkSwitch = switches.begin();
         networkSwitch != switches.end(); ++networkSwitch) {
        array.SetAddArrayEscaped("switches", networkSwitch->getConfig()->ToString());
    }
    JSONParse savedConfig;
    savedConfig.AddObject(array);

    const std::string path = vdeSwitchConfigPath();
    const std::string temporaryPath = path + ".tmp";
    std::ofstream output(temporaryPath.c_str(), std::ios::out | std::ios::trunc);
    if (!output.is_open()) return false;
    output << savedConfig.ToString();
    output.close();
    if (!output) {
        std::remove(temporaryPath.c_str());
        return false;
    }
    if (std::rename(temporaryPath.c_str(), path.c_str()) != 0) {
        std::remove(temporaryPath.c_str());
        return false;
    }
    return true;
}

void applyVdeSwitches(std::list<VDESwitch>& updatedSwitches) {
    for (std::list<VDESwitch>::iterator existing = vdeSwitches.begin();
         existing != vdeSwitches.end();) {
        std::string existingName;
        existing->getConfig()->GetValueString("name", &existingName);
        std::list<VDESwitch>::iterator updated = updatedSwitches.begin();
        for (; updated != updatedSwitches.end(); ++updated) {
            std::string updatedName;
            updated->getConfig()->GetValueString("name", &updatedName);
            if (updatedName == existingName) break;
        }

        if (updated == updatedSwitches.end()) {
            existing = vdeSwitches.erase(existing);
        } else {
            if (existing->getConfig()->ToString() != updated->getConfig()->ToString()) {
                existing->LoadConfig(updated->getConfig());
            }
            ++existing;
        }
    }

    for (std::list<VDESwitch>::iterator updated = updatedSwitches.begin();
         updated != updatedSwitches.end(); ++updated) {
        std::string updatedName;
        updated->getConfig()->GetValueString("name", &updatedName);
        bool found = false;
        for (std::list<VDESwitch>::iterator existing = vdeSwitches.begin();
             existing != vdeSwitches.end(); ++existing) {
            std::string existingName;
            existing->getConfig()->GetValueString("name", &existingName);
            if (existingName == updatedName) {
                found = true;
                break;
            }
        }
        if (!found) vdeSwitches.push_back(*updated);
    }
}

bool canUpdatePersistentVDESwitches(std::list<VDESwitch>& updatedSwitches) {
    for (std::list<VDESwitch>::iterator existing = vdeSwitches.begin();
         existing != vdeSwitches.end(); ++existing) {
        if (!existing->hasRunningProcesses()) continue;

        std::string existingName;
        existing->getConfig()->GetValueString("name", &existingName);
        std::list<VDESwitch>::iterator updated = updatedSwitches.begin();
        for (; updated != updatedSwitches.end(); ++updated) {
            std::string updatedName;
            updated->getConfig()->GetValueString("name", &updatedName);
            if (updatedName == existingName) break;
        }

        if (existing->keepRunningOnExit() &&
            (updated == updatedSwitches.end() ||
             existing->getConfig()->ToString() !=
                 updated->getConfig()->ToString())) return false;
        if (updated != updatedSwitches.end() &&
            existing->keepRunningOnExit() != updated->keepRunningOnExit()) {
            return false;
        }
    }
    return true;
}

std::string removeDaemonOption(const std::string& arguments) {
    std::string result;
    std::string::size_type position = 0;
    while (position < arguments.size()) {
        while (position < arguments.size() &&
               std::isspace(static_cast<unsigned char>(arguments[position]))) {
            ++position;
        }
        if (position == arguments.size()) break;

        const std::string::size_type start = position;
        std::string value;
        char quote = 0;
        bool escaped = false;
        while (position < arguments.size()) {
            const char character = arguments[position];
            if (escaped) {
                value += character;
                escaped = false;
            } else if (character == '\\' && quote != '\'') {
                escaped = true;
            } else if (quote != 0) {
                if (character == quote) quote = 0;
                else value += character;
            } else if (character == '"' || character == '\'') {
                quote = character;
            } else if (std::isspace(static_cast<unsigned char>(character))) {
                break;
            } else {
                value += character;
            }
            ++position;
        }
        if (escaped) value += '\\';
        if (value != "-d") {
            if (!result.empty()) result += ' ';
            result += arguments.substr(start, position - start);
        }
    }
    return result;
}

// Replaces every switch-directory placeholder in a string.
// Inputs: value is the original string; switchDirectory is the configured path.
// Output: the updated string; neither input is modified.
std::string replaceSwitchDirectory(const std::string& value,
                                   const std::string& switchDirectory) {
    const std::string placeholder = "%VDESWITCH_DIR%";
    std::string result = value;
    std::string::size_type position = 0;
    while ((position = result.find(placeholder, position)) != std::string::npos) {
        result.replace(position, placeholder.size(), switchDirectory);
        position += switchDirectory.size();
    }
    return result;
}

// Creates a directory if needed and verifies that the path is a directory.
// Input: path is the directory path to create or verify.
// Output: true if path exists as a directory; false on failure.
bool ensureDirectory(const std::string& path) {
    if (mkdir(path.c_str(), 0770) == 0 || errno == EEXIST) {
        struct stat info;
        return stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
    }
    return false;
}

// Creates the shared VDE directory and this switch's directory.
// Input: directory is this switch's directory path.
// Output: true if both directories exist; false if either cannot be ensured.
bool ensureSwitchDirectory(const std::string& directory) {
    if (!ensureDirectory(std::string(config.GetDataDir()) + "/vdeswitch")) return false;
    return ensureDirectory(directory);
}

bool isSafeSwitchName(const std::string& value) {
    return !value.empty() && value != "." && value != ".." &&
        value.find('/') == std::string::npos;
}

bool isSafeSshValue(const std::string& value, bool host) {
    if (value.empty() || value[0] == '-') return false;
    for (std::string::const_iterator character = value.begin();
         character != value.end(); ++character) {
        const char c = *character;
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '.' ||
            c == '-' || c == '_' || (host && (c == ':' || c == '[' || c == ']'))) {
            continue;
        }
        return false;
    }
    return true;
}

bool isSafeRemoteSocket(const std::string& value) {
    for (std::string::const_iterator character = value.begin();
         character != value.end(); ++character) {
        const char c = *character;
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '/' ||
            c == '.' || c == '_' || c == '-') continue;
        return false;
    }
    return true;
}

bool isSafeTapInterfaceName(const std::string& value) {
    if (value.empty() || value.size() > 15 || value[0] == '-') return false;
    for (std::string::const_iterator character = value.begin();
         character != value.end(); ++character) {
        const unsigned char byte = static_cast<unsigned char>(*character);
        if (std::isalnum(byte) || *character == '_' || *character == '.' ||
            *character == '-') continue;
        return false;
    }
    return value != "." && value != "..";
}

bool isDpipeCommand(const std::string& command) {
    const std::string::size_type separator = command.find_last_of('/');
    return command.substr(separator == std::string::npos ? 0 : separator + 1) == "dpipe";
}

std::string quoteArgument(const std::string& value) {
    std::string quoted = "\"";
    for (std::string::const_iterator character = value.begin();
         character != value.end(); ++character) {
        if (*character == '\\' || *character == '"') quoted += '\\';
        quoted += *character;
    }
    quoted += '"';
    return quoted;
}

} // namespace

// Creates an unconfigured plug with no running process.
// Inputs: none. Output: an empty VDE plug.
VDEPlugs::VDEPlugs() {
    sshPort = 22;
}

// Stops the plug process before destroying the plug.
// Input: none. Output: none.
VDEPlugs::~VDEPlugs() {
    if (runApp.IsPersistent()) runApp.Detach();
    else Terminate(config.GetTerminateTimeout());
}

// Loads a plug's name, executable, and optional arguments from JSON.
// Input: plugConfig is the JSON object describing the plug.
// Output: true if required fields are valid; false otherwise.
bool VDEPlugs::LoadConfig(JSONParse *plugConfig) {
    if (plugConfig == nullptr) return false;

    std::string newName;
    std::string newType;
    std::string newCommand;
    std::string newArgs;
    std::string newPeerSwitchName;
    std::string newSshHost;
    std::string newSshUser;
    std::string newRemoteSocket;
    std::string newTapInterface;
    int newSshPort = 22;
    if (!plugConfig->GetValueString("name", &newName) || newName.empty()) {
        return false;
    }
    if (!plugConfig->GetValueString("type", &newType)) newType = "custom_dpipe";
    plugConfig->GetValueString("args", &newArgs);

    if (newType == "local_pair") {
        if (!plugConfig->GetValueString("peer_switch", &newPeerSwitchName) ||
            !isSafeSwitchName(newPeerSwitchName)) return false;
        newCommand = "dpipe";
    } else if (newType == "ssh_tunnel") {
        if (!plugConfig->GetValueString("ssh_host", &newSshHost) ||
            !isSafeSshValue(newSshHost, true) ||
            !plugConfig->GetValueString("ssh_user", &newSshUser) ||
            !isSafeSshValue(newSshUser, false)) return false;
        plugConfig->GetValueInt("ssh_port", &newSshPort);
        if (newSshPort < 1 || newSshPort > 65535) return false;
        plugConfig->GetValueString("remote_socket", &newRemoteSocket);
        if (!isSafeRemoteSocket(newRemoteSocket)) return false;
        newCommand = "dpipe";
    } else if (newType == "custom_dpipe") {
        if (!plugConfig->GetValueString("cmd", &newCommand) || newCommand.empty()) {
            return false;
        }
        if (isDpipeCommand(newCommand)) {
            newArgs = removeDaemonOption(newArgs);
        }
    } else if (newType == "vde_plug2tap") {
        if (!plugConfig->GetValueString("tap_interface", &newTapInterface) ||
            !isSafeTapInterfaceName(newTapInterface)) return false;
        newCommand = "vde_plug2tap";
    } else {
        return false;
    }

    name = newName;
    type = newType;
    cmd = newCommand;
    args = newArgs;
    tapInterface = newTapInterface;
    peerSwitchName = newPeerSwitchName;
    sshHost = newSshHost;
    sshUser = newSshUser;
    remoteSocket = newRemoteSocket;
    sshPort = newSshPort;
    return true;
}

// Starts the configured plug with its switch-directory placeholder expanded.
// Input: none; configuration must have been loaded first.
// Output: true if process startup succeeds; false if not configured or already running.
bool VDEPlugs::Run(const std::string& persistentStatePath) {
    debug ("Name: %s", name.c_str());
    if (name.empty() || cmd.empty() || runApp.IsRunning()) return false;
    std::string launchCommand = cmd;
    std::string launchArgs = replaceSwitchDirectory(args, vdeSwitchDir);
    if (type == "local_pair") {
        const std::string peerDirectory =
            std::string(config.GetDataDir()) + "/vdeswitch/" + peerSwitchName;
        launchCommand = "dpipe";
        launchArgs = "vde_plug " + quoteArgument(vdeSwitchDir) +
            " = vde_plug " + quoteArgument(peerDirectory);
    } else if (type == "vde_plug2tap") {
        launchArgs = "-s " + quoteArgument(vdeSwitchDir) + " " +
            quoteArgument(tapInterface);
    } else if (type == "ssh_tunnel") {
        const std::string privateKey =
            config.GetDataDir() + "/ssh/id_ed25519";
        if (access(privateKey.c_str(), R_OK) != 0) return false;

        std::string remoteCommand = "vde_plug";
        if (!remoteSocket.empty()) remoteCommand += " -s " + remoteSocket;
        launchCommand = "dpipe";
        launchArgs = "vde_plug " + quoteArgument(vdeSwitchDir) +
            " = ssh -T -p " + std::to_string(sshPort) +
            " -i " + quoteArgument(privateKey) +
            " -o BatchMode=yes -o StrictHostKeyChecking=yes"
            " -o UserKnownHostsFile=" + quoteArgument(sshKnownHostsPath()) +
            " -o GlobalKnownHostsFile=/dev/null"
            " -o ConnectTimeout=10 -o ServerAliveInterval=30"
            " -o ServerAliveCountMax=3 " +
            quoteArgument(sshUser + "@" + sshHost) + " " + remoteCommand;
    }

    debug ("Command: %s Args:%s", launchCommand.c_str(), launchArgs.c_str());

    return persistentStatePath.empty()
        ? runApp.Run(launchCommand, launchArgs)
        : runApp.RunPersistent(launchCommand, launchArgs, persistentStatePath);
}

// Immediately kills the plug process if it is running.
// Input: none.
// Output: true if the plug is stopped; false if it remains running.
bool VDEPlugs::Kill() {
    if (!runApp.IsRunning()) return true;
    runApp.Kill();
    return !runApp.IsRunning();
}

// Gracefully stops the plug, force-killing it if the termination timeout expires.
// Input: none.
// Output: true if the plug is stopped; false if it remains running.
bool VDEPlugs::Terminate(int timeoutSeconds) {
    return runApp.Terminate(timeoutSeconds);
}

// Checks whether the plug process is currently running.
// Input: none.
// Output: true if running; false if stopped.
bool VDEPlugs::isRunning() {
    return runApp.IsRunning();
}

// Creates an unconfigured switch with no running process.
// Inputs: none. Output: an empty VDE switch.
VDESwitch::VDESwitch() {
    startOnApplicationStart = false;
    keepRunningOnExitValue = false;
    restartArmed = false;
    restartOnFailure = false;
    restartCount = 0;
}

// Stops tracked processes before destroying the switch.
VDESwitch::~VDESwitch() {
    restartArmed = false;
    if (runApp.IsPersistent()) runApp.Detach();
    else runApp.Terminate(::config.GetTerminateTimeout());
}

bool VDESwitch::Terminate(int timeoutSeconds) {
    restartArmed = false;
    bool stopped = true;
    for (std::list<VDEPlugs>::iterator plug = plugs.begin();
         plug != plugs.end(); ++plug) {
        if (!plug->Terminate(timeoutSeconds)) stopped = false;
    }
    if (!runApp.Terminate(timeoutSeconds)) stopped = false;
    return stopped;
}

// Loads switch settings and its uniquely named plug configurations from JSON.
// Input: switchConfig is the JSON object describing the switch and its plugs.
// Output: true if the configuration is valid and loaded; false otherwise.
bool VDESwitch::LoadConfig(JSONParse *switchConfig) {
    if (switchConfig == nullptr) return false;

    std::string newName;
    std::string newCommand;
    std::string newArgs;
    int startOnApplicationStartValue = 0;
    int keepRunningOnExitConfig = 0;
    int restartOnFailureValue = 0;
    if (!switchConfig->GetValueString("name", &newName) || newName.empty() ||
        newName == "." || newName == ".." ||
        newName.find('/') != std::string::npos ||
        !switchConfig->GetValueString("cmd", &newCommand) || newCommand.empty()) {
        return false;
    }
    switchConfig->GetValueString("args", &newArgs);
    newArgs = removeDaemonOption(newArgs);
    switchConfig->GetValueInt("start_on_application_start", &startOnApplicationStartValue);
    switchConfig->GetValueInt("keep_running_on_exit", &keepRunningOnExitConfig);
    switchConfig->GetValueInt("restart_on_failure", &restartOnFailureValue);

    const std::string newSwitchDirectory =
        std::string(::config.GetDataDir()) + "/vdeswitch/" + newName;
    std::list<VDEPlugs> newPlugs;
    JSONParse plugConfig;
    for (int index = 0;
         switchConfig->GetObjectIdx("plugs", index, &plugConfig);
         ++index) {
        VDEPlugs plug;
        if (!plug.LoadConfig(&plugConfig)) return false;
        if (plug.type == "local_pair" && plug.peerSwitchName == newName) return false;
        plug.vdeSwitchDir = newSwitchDirectory;
        for (std::list<VDEPlugs>::const_iterator existing = newPlugs.begin();
             existing != newPlugs.end(); ++existing) {
            if (existing->name == plug.name) return false;
        }
        newPlugs.push_back(plug);
    }

    JSONParse updatedConfig;
    const std::list<JSONElement> elements = switchConfig->GetElements();
    for (std::list<JSONElement>::const_iterator element = elements.begin();
         element != elements.end(); ++element) {
        if (element->name != "args" &&
            element->name != "start_on_application_start" &&
            element->name != "keep_running_on_exit" &&
            element->name != "restart_on_failure") {
            updatedConfig.AddObject(*element);
        }
    }
    updatedConfig.AddObject("args", newArgs);
    updatedConfig.AddObject("start_on_application_start",
                            startOnApplicationStartValue != 0 ? 1 : 0);
    updatedConfig.AddObject("keep_running_on_exit",
                            keepRunningOnExitConfig != 0 ? 1 : 0);
    updatedConfig.AddObject("restart_on_failure",
                            restartOnFailureValue != 0 ? 1 : 0);
    config.Set(updatedConfig.ToString());
    name = newName;
    cmd = newCommand;
    args = newArgs;
    vdeSwitchDir = newSwitchDirectory;
    startOnApplicationStart = startOnApplicationStartValue != 0;
    keepRunningOnExitValue = keepRunningOnExitConfig != 0;
    restartOnFailure = restartOnFailureValue != 0;
    plugs.swap(newPlugs);
    return true;
}

// Creates the switch directory and starts the configured switch in the foreground
// so its process status remains observable.
// Input: none; configuration must have been loaded first.
// Output: true if the process started or was already running; false on failure.
bool VDESwitch::Run() {
    return Run(true);
}

bool VDESwitch::Run(bool startPlugs) {
    debug ("name: %s Start:%d", name.c_str(), startPlugs);
    if (name.empty() || cmd.empty()) {
        debugerror("Cannot run VDE switch without a valid configuration.\n");
        return false;
    }
    if (!runApp.IsRunning()) {
        restartCount = 0;
        if (!startProcess()) return false;
    }

    if (!startPlugs) return true;

    bool plugsStarted = true;
    for (std::list<VDEPlugs>::iterator plug = plugs.begin();
         plug != plugs.end(); ++plug) {
        const std::string statePath = keepRunningOnExitValue
            ? vdeProcessStatePath("plug", name + ":" + plug->name) : "";
        if (!plug->isRunning() && !plug->Run(statePath)) {
            debugerror("Cannot start VDE plug: %s\n", plug->name.c_str());
            plugsStarted = false;
        }
    }
    return plugsStarted;
}

bool VDESwitch::startProcess() {
    if (!ensureSwitchDirectory(vdeSwitchDir)) {
        debugerror("Cannot create VDE switch directory: %s\n", vdeSwitchDir.c_str());
        return false;
    }

    const std::string launchArgs = replaceSwitchDirectory(args, vdeSwitchDir);
    debug ("Command: %s Args:%s", cmd.c_str(), launchArgs.c_str());
    const bool started = keepRunningOnExitValue
        ? runApp.RunPersistent(cmd, launchArgs,
            vdeProcessStatePath("switch", name))
        : runApp.Run(cmd, launchArgs);
    if (!started) {
        debugerror("Cannot start VDE switch: %s\n", cmd.c_str());
        return false;
    }
    restartArmed = true;
    processStartedAt = std::chrono::steady_clock::now();
    return true;
}

void VDESwitch::Monitor() {
    const std::chrono::steady_clock::time_point now =
        std::chrono::steady_clock::now();
    if (runApp.IsRunning()) {
        if (now - processStartedAt > std::chrono::seconds(600)) {
            restartCount = 0;
        }
        return;
    }

    if (!restartArmed) return;
    restartArmed = false;
    if (!restartOnFailure || restartCount >= 5) return;

    ++restartCount;
    if (!startProcess()) return;
    for (std::list<VDEPlugs>::iterator plug = plugs.begin();
         plug != plugs.end(); ++plug) {
        const std::string statePath = keepRunningOnExitValue
            ? vdeProcessStatePath("plug", name + ":" + plug->name) : "";
        if (!plug->isRunning() && !plug->Run(statePath)) {
            debugerror("Cannot restart VDE plug: %s\n", plug->name.c_str());
        }
    }
}

// Checks whether the switch process is currently running.
// Input: none.
// Output: true if running; false if stopped.
bool VDESwitch::isRunning() {
    return runApp.IsRunning();
}

bool VDESwitch::hasRunningProcesses() {
    if (isRunning()) return true;
    for (std::list<VDEPlugs>::iterator plug = plugs.begin();
         plug != plugs.end(); ++plug) {
        if (plug->isRunning()) return true;
    }
    return false;
}

void VDESwitch::AttachPersistentProcesses() {
    if (!keepRunningOnExitValue) return;
    if (runApp.AttachPersistent(vdeProcessStatePath("switch", name))) {
        restartArmed = true;
        restartCount = 0;
        processStartedAt = std::chrono::steady_clock::now();
    }
    for (std::list<VDEPlugs>::iterator plug = plugs.begin();
         plug != plugs.end(); ++plug) {
        plug->runApp.AttachPersistent(
            vdeProcessStatePath("plug", name + ":" + plug->name));
    }
}

// Gets a plug's captured standard output buffer.
// Input: plugName identifies the configured plug.
// Output: that plug's output buffer, or an empty buffer if the plug is unknown.
Buffer VDESwitch::getPlugStdOutBuffer(std::string plugName) {
    for (std::list<VDEPlugs>::iterator plug = plugs.begin();
         plug != plugs.end(); ++plug) {
        if (plug->name == plugName) return plug->getStdOutBuffer();
    }
    return Buffer(0);
}

// Gets a plug's captured standard error buffer.
// Input: plugName identifies the configured plug.
// Output: that plug's error buffer, or an empty buffer if the plug is unknown.
Buffer VDESwitch::getPlugStdErrBuffer(std::string plugName) {
    for (std::list<VDEPlugs>::iterator plug = plugs.begin();
         plug != plugs.end(); ++plug) {
        if (plug->name == plugName) return plug->getStdErrBuffer();
    }
    return Buffer(0);
}

// Gets a plug's process exit code.
// Input: plugName identifies the configured plug.
// Output: the exit code, or -1 if the plug is unknown or has not exited.
int VDESwitch::getPlugExitCode(std::string plugName) {
    for (std::list<VDEPlugs>::iterator plug = plugs.begin();
         plug != plugs.end(); ++plug) {
        if (plug->name == plugName) return plug->getExitCode();
    }
    return -1;
}

// Checks whether a named plug process is running.
// Input: plugName identifies the configured plug.
// Output: true if it is running; false if stopped or unknown.
bool VDESwitch::isPlugRunning(std::string plugName) {
    for (std::list<VDEPlugs>::iterator plug = plugs.begin();
         plug != plugs.end(); ++plug) {
        if (plug->name == plugName) return plug->isRunning();
    }
    return false;
}

// Starts a named plug after ensuring the switch directory exists.
// Input: plugName identifies the configured plug.
// Output: true if startup succeeds; false if unknown, already running, or startup fails.
bool VDESwitch::runPlug(std::string plugName) {
    if (!ensureSwitchDirectory(vdeSwitchDir)) {
        debugerror("Cannot create VDE switch directory: %s\n", vdeSwitchDir.c_str());
        return false;
    }
    for (std::list<VDEPlugs>::iterator plug = plugs.begin();
         plug != plugs.end(); ++plug) {
        if (plug->name == plugName) {
            const std::string statePath = keepRunningOnExitValue
                ? vdeProcessStatePath("plug", name + ":" + plug->name) : "";
            return plug->Run(statePath);
        }
    }
    return false;
}

// Immediately kills a named plug process.
// Input: plugName identifies the configured plug.
// Output: true if it is stopped; false if unknown or still running.
bool VDESwitch::killPlug(std::string plugName) {
    for (std::list<VDEPlugs>::iterator plug = plugs.begin();
         plug != plugs.end(); ++plug) {
        if (plug->name == plugName) return plug->Kill();
    }
    return false;
}

// Gracefully stops a named plug, force-killing it if the timeout expires.
// Input: plugName identifies the configured plug.
// Output: true if it is stopped; false if unknown or still running.
bool VDESwitch::terminatePlug(std::string plugName) {
    for (std::list<VDEPlugs>::iterator plug = plugs.begin();
         plug != plugs.end(); ++plug) {
        if (plug->name == plugName)
            return plug->Terminate(::config.GetTerminateTimeout());
    }
    return false;
}

bool LoadVDESwitches() {
    if (vdeSwitchesLoaded) return true;

    const std::string path = vdeSwitchConfigPath();
    struct stat fileInfo;
    if (stat(path.c_str(), &fileInfo) != 0) {
        if (errno != ENOENT) return false;
        vdeSwitchesLoaded = true;
        return true;
    }

    std::ifstream input(path.c_str());
    if (!input.is_open()) return false;
    std::ostringstream contents;
    contents << input.rdbuf();
    JSONParse savedConfig(contents.str());
    std::list<VDESwitch> loaded;
    if (!parseSwitches(&savedConfig, loaded)) return false;
    vdeSwitches.swap(loaded);
    vdeSwitchesLoaded = true;
    return true;
}

bool SetVDESwitches(JSONParse *switchConfig) {
    std::list<VDESwitch> updatedSwitches;
    if (!LoadVDESwitches() || !parseSwitches(switchConfig, updatedSwitches) ||
        !canUpdatePersistentVDESwitches(updatedSwitches) ||
        !saveVdeSwitches(updatedSwitches)) {
        return false;
    }
    applyVdeSwitches(updatedSwitches);
    vdeSwitchesLoaded = true;
    return true;
}

bool ControlVDESwitch(const std::string& name, bool start) {
    if (!LoadVDESwitches() || name.empty()) return false;

    for (std::list<VDESwitch>::iterator networkSwitch = vdeSwitches.begin();
         networkSwitch != vdeSwitches.end(); ++networkSwitch) {
        std::string switchName;
        networkSwitch->getConfig()->GetValueString("name", &switchName);
        if (switchName != name) continue;

        if (start) return networkSwitch->Run();
        return networkSwitch->Terminate(config.GetTerminateTimeout());
    }
    return false;
}

bool ControlVDESwitchPlug(const std::string& switchName,
                          const std::string& plugName, bool start) {
    if (!LoadVDESwitches() || switchName.empty() || plugName.empty()) return false;

    for (std::list<VDESwitch>::iterator networkSwitch = vdeSwitches.begin();
         networkSwitch != vdeSwitches.end(); ++networkSwitch) {
        std::string configuredName;
        networkSwitch->getConfig()->GetValueString("name", &configuredName);
        if (configuredName != switchName) continue;

        if (start) {
            if (!networkSwitch->isRunning()) return false;
            return networkSwitch->runPlug(plugName);
        }
        return networkSwitch->terminatePlug(plugName);
    }
    return false;
}

bool GetSSHPublicKey(std::string& publicKey) {
    return readSshPublicKey(publicKey);
}

bool CreateSSHKey(std::string& publicKey) {
    publicKey.clear();
    return createSshKeyPair() && readSshPublicKey(publicKey);
}

bool AddSSHHostKey(const std::string& host, int port,
                   const std::string& publicKey, std::string& error) {
    error.clear();
    return addSshKnownHost(host, port, publicKey, error);
}

bool FetchSSHHostKey(const std::string& host, int port,
                     std::string& publicKey, std::string& error) {
    error.clear();
    return fetchSshHostKey(host, port, publicKey, error);
}

void StartVDESwitchesOnApplicationStart() {
    std::string publicKey;
    if (!readSshPublicKey(publicKey) &&
        (!createSshKeyPair() || !readSshPublicKey(publicKey))) {
        debugerror("Could not create or read the app-wide SSH key.\n");
    }

    if (!LoadVDESwitches()) {
        debugerror("Could not load VDE switch configurations at application startup.\n");
        return;
    }

    for (std::list<VDESwitch>::iterator networkSwitch = vdeSwitches.begin();
         networkSwitch != vdeSwitches.end(); ++networkSwitch) {
        networkSwitch->AttachPersistentProcesses();
        if (networkSwitch->shouldStartOnApplicationStart()) networkSwitch->Run(false);
    }
    for (std::list<VDESwitch>::iterator networkSwitch = vdeSwitches.begin();
         networkSwitch != vdeSwitches.end(); ++networkSwitch) {
        if (networkSwitch->shouldStartOnApplicationStart()) networkSwitch->Run(true);
    }
}

void MonitorVDESwitches() {
    if (!LoadVDESwitches()) return;
    for (std::list<VDESwitch>::iterator networkSwitch = vdeSwitches.begin();
         networkSwitch != vdeSwitches.end(); ++networkSwitch) {
        networkSwitch->Monitor();
    }
}
