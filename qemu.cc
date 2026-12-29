#include <cctype>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <limits>
#include <random>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include <UDPTCPNetwork.h>

#include "configuration.h"
#include "runapp.h"
#include "qemu.h"
#include "qemuwebgui.h"

namespace {

bool readString(JSONParse *json, const std::string& key, std::string& value,
                bool required = false) {
    if (json->GetValueString(key, &value)) return !required || !value.empty();
    value.clear();
    return !required;
}

bool validVncPassword(const std::string& password) {
    if (password.empty() || password.size() > 8) return false;
    for (std::string::const_iterator character = password.begin();
         character != password.end(); ++character) {
        const unsigned char value = static_cast<unsigned char>(*character);
        if (value < 0x20 || value > 0x7e) return false;
    }
    return true;
}

bool validVncPasswordId(const std::string& id) {
    if (id.size() != 32) return false;
    for (std::string::const_iterator character = id.begin();
         character != id.end(); ++character) {
        if (!std::isxdigit(static_cast<unsigned char>(*character))) return false;
    }
    return true;
}

std::string vncPasswordPath(const std::string& id) {
    return config.GetDataDir() + "/qemu-vnc-" + id + ".secret";
}

bool vncPasswordFileExists(const std::string& id) {
    if (!validVncPasswordId(id)) return false;
    struct stat info;
    return lstat(vncPasswordPath(id).c_str(), &info) == 0 &&
        S_ISREG(info.st_mode) && (info.st_mode & 0077) == 0;
}

bool createVncPasswordFile(const std::string& password, std::string& id) {
    int randomFd = open("/dev/urandom", O_RDONLY);
    if (randomFd < 0) return false;
    unsigned char randomBytes[16];
    size_t readCount = 0;
    while (readCount < sizeof(randomBytes)) {
        const ssize_t count = read(randomFd, randomBytes + readCount,
                                   sizeof(randomBytes) - readCount);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            close(randomFd);
            return false;
        }
        readCount += static_cast<size_t>(count);
    }
    close(randomFd);

    static const char hex[] = "0123456789abcdef";
    id.clear();
    for (size_t index = 0; index < sizeof(randomBytes); ++index) {
        id += hex[randomBytes[index] >> 4];
        id += hex[randomBytes[index] & 0x0f];
    }

    const std::string path = vncPasswordPath(id);
    int passwordFd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL,
                          S_IRUSR | S_IWUSR);
    if (passwordFd < 0) return false;
    size_t written = 0;
    while (written < password.size()) {
        const ssize_t count = write(passwordFd, password.data() + written,
                                    password.size() - written);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            close(passwordFd);
            std::remove(path.c_str());
            return false;
        }
        written += static_cast<size_t>(count);
    }
    if (close(passwordFd) != 0) {
        std::remove(path.c_str());
        return false;
    }
    return true;
}

bool readIndex(JSONParse *json, int& index) {
    return json->GetValueInt("idx", &index) && index >= 0;
}

std::string quoteArgument(const std::string& argument) {
    std::string result = "\"";
    for (std::string::const_iterator character = argument.begin();
         character != argument.end(); ++character) {
        if (*character == '\\' || *character == '"') result += '\\';
        result += *character;
    }
    return result + '"';
}

void appendArgument(std::string& arguments, const std::string& argument) {
    if (argument.empty()) return;
    if (!arguments.empty()) arguments += ' ';
    arguments += quoteArgument(argument);
}

std::string driveArgument(JSONParse *disk, int index) {
    std::string path;
    std::string device;
    std::string format;
    std::string driveInterface;
    std::string driveId;
    std::string driveOptions;
    if (!readString(disk, "path", path, true) ||
        !readString(disk, "device", device, true)) return "";
    readString(disk, "format", format);
    readString(disk, "drive_interface", driveInterface);
    readString(disk, "drive_id", driveId);
    readString(disk, "drive_options", driveOptions);

    std::ostringstream result;
    result << "file=" << path;
    if (format == "iso") format = "raw";
    if (!format.empty()) result << ",format=" << format;
    if (!driveInterface.empty()) {
        result << ",if=" << driveInterface;
    } else if (device == "cdrom") {
        result << ",if=ide,index=" << 2 + index << ",media=cdrom";
    } else if (device.size() >= 3 && device[0] == 'h' && device[1] == 'd' &&
               std::isalpha(static_cast<unsigned char>(device[2]))) {
        int driveIndex = static_cast<int>(
            std::tolower(static_cast<unsigned char>(device[2])) - 'a');
        if (device.size() > 3 &&
            std::isdigit(static_cast<unsigned char>(device[3]))) {
            driveIndex += 4 * (device[3] - '0');
        } else {
            driveIndex = index;
        }
        result << ",if=ide,index=" << driveIndex << ",media=disk";
    } else {
        result << ",if=" << device << ",index=" << index << ",media=disk";
    }
    if (!driveId.empty()) result << ",id=" << driveId;
    if (!driveOptions.empty()) result << ',' << driveOptions;
    return result.str();
}

bool isSafeName(const std::string& value) {
    if (value.empty() || value == "." || value == "..") return false;
    for (std::string::const_iterator character = value.begin();
         character != value.end(); ++character) {
        const unsigned char c = static_cast<unsigned char>(*character);
        if (!std::isalnum(c) && c != '_' && c != '-') return false;
    }
    return true;
}

std::string jsonStringValue(const std::string& value) {
    static const char hex[] = "0123456789abcdef";
    std::string escaped = "\"";
    for (std::string::const_iterator character = value.begin();
         character != value.end(); ++character) {
        const unsigned char byte = static_cast<unsigned char>(*character);
        switch (byte) {
            case '"': escaped += "\\\""; break;
            case '\\': escaped += "\\\\"; break;
            case '\b': escaped += "\\b"; break;
            case '\f': escaped += "\\f"; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\t': escaped += "\\t"; break;
            default:
                if (byte < 0x20) {
                    escaped += "\\u00";
                    escaped += hex[byte >> 4];
                    escaped += hex[byte & 0x0f];
                } else {
                    escaped += static_cast<char>(byte);
                }
                break;
        }
    }
    escaped += '"';
    return escaped;
}

void addJsonString(JSONParse& object, const std::string& name,
                   const std::string& value) {
    JSONElement element;
    element.SetObject(name, jsonStringValue(value));
    object.AddObject(element);
}

bool hasArray(JSONParse *json, const std::string& arrayName) {
    const std::list<JSONElement> elements = json->GetElements();
    for (std::list<JSONElement>::const_iterator element = elements.begin();
         element != elements.end(); ++element) {
        if (element->name == arrayName && element->type == JSON_T_ARRAY) return true;
    }
    return false;
}

std::string qemuConfigPath() {
    return config.GetDataDir() + "/qemus.json";
}

bool parseQEMUs(JSONParse *json, std::list<QEMU>& machines) {
    if (json == nullptr || !hasArray(json, "machines")) return false;

    std::list<QEMU> loaded;
    std::list<std::string> names;
    JSONParse machineConfig;
    for (int index = 0;
         json->GetObjectIdx("machines", index, &machineConfig); ++index) {
        QEMU machine;
        if (!machine.LoadConfig(&machineConfig)) return false;

        std::string name;
        if (!machineConfig.GetValueString("name", &name)) return false;
        for (std::list<std::string>::const_iterator existing = names.begin();
             existing != names.end(); ++existing) {
            if (*existing == name) return false;
        }
        names.push_back(name);
        loaded.push_back(machine);
    }
    machines.swap(loaded);
    return true;
}

bool referencesConfiguredSwitches(std::list<QEMU>& machines) {
    bool switchesLoaded = false;
    for (std::list<QEMU>::iterator machine = machines.begin();
         machine != machines.end(); ++machine) {
        JSONParse interfaceConfig;
        for (int index = 0;
             machine->getConfig()->GetObjectIdx("networkInterfaces", index,
                                                &interfaceConfig);
             ++index) {
            std::string type;
            std::string switchName;
            if (!interfaceConfig.GetValueString("type", &type) ||
                type != "vdeswitch" ||
                !interfaceConfig.GetValueString("switch_name", &switchName)) continue;
            if (!switchesLoaded) {
                if (!LoadVDESwitches()) return false;
                switchesLoaded = true;
            }
            bool found = false;
            for (std::list<VDESwitch>::iterator networkSwitch = vdeSwitches.begin();
                 networkSwitch != vdeSwitches.end(); ++networkSwitch) {
                std::string configuredName;
                networkSwitch->getConfig()->GetValueString("name", &configuredName);
                if (configuredName == switchName) {
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
    }
    return true;
}

bool hasUniqueVncPorts(std::list<QEMU>& machines) {
    std::list<int> ports;
    for (std::list<QEMU>::iterator machine = machines.begin();
         machine != machines.end(); ++machine) {
        std::string display;
        if (!machine->getConfig()->GetValueString("display", &display) ||
            display != "vnc") continue;
        int port = 5900;
        machine->getConfig()->GetValueInt("vnc_port", &port);
        for (std::list<int>::const_iterator existing = ports.begin();
             existing != ports.end(); ++existing) {
            if (*existing == port) return false;
        }
        ports.push_back(port);
    }
    return true;
}

bool hasVncPasswordId(std::list<QEMU>& machines, const std::string& id) {
    for (std::list<QEMU>::iterator machine = machines.begin();
         machine != machines.end(); ++machine) {
        std::string configuredId;
        if (machine->getConfig()->GetValueString("vnc_password_id",
                                                 &configuredId) &&
            configuredId == id) return true;
    }
    return false;
}

void removeUnusedVncPasswordFiles(std::list<QEMU>& previousMachines,
                                 std::list<QEMU>& updatedMachines) {
    for (std::list<QEMU>::iterator machine = previousMachines.begin();
         machine != previousMachines.end(); ++machine) {
        std::string id;
        if (!machine->getConfig()->GetValueString("vnc_password_id", &id) ||
            !validVncPasswordId(id) ||
            hasVncPasswordId(updatedMachines, id)) continue;
        const std::string path = vncPasswordPath(id);
        if (std::remove(path.c_str()) != 0 && errno != ENOENT) {
            debugerror("Could not remove unused VNC password file '%s'.\n",
                       path.c_str());
        }
    }
}

bool saveQEMUs(std::list<QEMU>& machines) {
    JSONElement array;
    array.SetArray("machines");
    for (std::list<QEMU>::iterator machine = machines.begin();
         machine != machines.end(); ++machine) {
        array.SetAddArrayEscaped("machines", machine->getConfig()->ToString());
    }
    JSONParse savedConfig;
    savedConfig.AddObject(array);

    const std::string path = qemuConfigPath();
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

void applyQEMUs(std::list<QEMU>& updatedMachines) {
    for (std::list<QEMU>::iterator existing = qemus.begin();
         existing != qemus.end();) {
        std::string existingName;
        existing->getConfig()->GetValueString("name", &existingName);
        std::list<QEMU>::iterator updated = updatedMachines.begin();
        for (; updated != updatedMachines.end(); ++updated) {
            std::string updatedName;
            updated->getConfig()->GetValueString("name", &updatedName);
            if (updatedName == existingName) break;
        }
        if (updated == updatedMachines.end()) {
            existing = qemus.erase(existing);
        } else {
            if (existing->getConfig()->ToString() != updated->getConfig()->ToString()) {
                existing->LoadConfig(updated->getConfig());
            }
            ++existing;
        }
    }

    for (std::list<QEMU>::iterator updated = updatedMachines.begin();
         updated != updatedMachines.end(); ++updated) {
        std::string updatedName;
        updated->getConfig()->GetValueString("name", &updatedName);
        bool found = false;
        for (std::list<QEMU>::iterator existing = qemus.begin();
             existing != qemus.end(); ++existing) {
            std::string existingName;
            existing->getConfig()->GetValueString("name", &existingName);
            if (existingName == updatedName) {
                found = true;
                break;
            }
        }
        if (!found) qemus.push_back(*updated);
    }
}

bool canUpdatePersistentQEMUs(std::list<QEMU>& updatedMachines) {
    for (std::list<QEMU>::iterator existing = qemus.begin();
         existing != qemus.end(); ++existing) {
        if (!existing->IsRunning()) continue;

        std::string existingName;
        existing->getConfig()->GetValueString("name", &existingName);
        std::list<QEMU>::iterator updated = updatedMachines.begin();
        for (; updated != updatedMachines.end(); ++updated) {
            std::string updatedName;
            updated->getConfig()->GetValueString("name", &updatedName);
            if (updatedName == existingName) break;
        }

        if (existing->keepRunningOnExit() &&
            (updated == updatedMachines.end() ||
             !updated->keepRunningOnExit())) return false;
        if (updated != updatedMachines.end() &&
            existing->keepRunningOnExit() != updated->keepRunningOnExit()) {
            return false;
        }
    }
    return true;
}

void replaceConfigArray(JSONParse& root, const std::string& arrayName,
                        const std::list<std::string>& values) {
    JSONParse updated;
    const std::list<JSONElement> elements = root.GetElements();
    for (std::list<JSONElement>::const_iterator element = elements.begin();
         element != elements.end(); ++element) {
        if (element->name != arrayName) updated.AddObject(*element);
    }
    JSONElement array;
    array.SetArray(arrayName);
    for (std::list<std::string>::const_iterator value = values.begin();
         value != values.end(); ++value) {
        array.SetAddArrayEscaped(arrayName, *value);
    }
    updated.AddObject(array);
    root.Set(updated.ToString());
}

bool replaceStringValue(JSONParse& object, const std::string& key,
                        const std::string& value) {
    JSONParse updated;
    const std::list<JSONElement> elements = object.GetElements();
    for (std::list<JSONElement>::const_iterator element = elements.begin();
         element != elements.end(); ++element) {
        if (element->name != key) updated.AddObject(*element);
    }
    updated.AddObject(key, value);
    object.Set(updated.ToString());
    return true;
}

void removeConfigValue(JSONParse& object, const std::string& key) {
    JSONParse updated;
    const std::list<JSONElement> elements = object.GetElements();
    for (std::list<JSONElement>::const_iterator element = elements.begin();
         element != elements.end(); ++element) {
        if (element->name != key) updated.AddObject(*element);
    }
    object.Set(updated.ToString());
}

std::string normalizedDirectory(const std::string& path) {
    if (path.empty()) return path;
    std::string result = path;
    while (result.size() > 1 && result[result.size() - 1] == '/') {
        result.erase(result.size() - 1);
    }
    return result;
}

std::string safeDiskPrefix(const std::string& vmName) {
    std::string result;
    for (std::string::const_iterator character = vmName.begin();
         character != vmName.end(); ++character) {
        const unsigned char c = static_cast<unsigned char>(*character);
        if (std::isalnum(c) || c == '-' || c == '_') {
            result += static_cast<char>(c);
        } else if (!result.empty() && result[result.size() - 1] != '-') {
            result += '-';
        }
        if (result.size() >= 80) break;
    }
    while (!result.empty() && result[result.size() - 1] == '-') {
        result.erase(result.size() - 1);
    }
    return result.empty() ? "vm" : result;
}

bool validImageBasename(const std::string& name) {
    if (name.empty() || name == "." || name == ".." ||
        name.find('/') != std::string::npos ||
        name.find('\\') != std::string::npos) return false;
    for (std::string::const_iterator character = name.begin();
         character != name.end(); ++character) {
        if (static_cast<unsigned char>(*character) < 0x20) return false;
    }
    return true;
}

std::string lowerExtension(const std::string& name) {
    const std::string::size_type dot = name.find_last_of('.');
    if (dot == std::string::npos) return "";
    std::string extension = name.substr(dot);
    for (std::string::iterator character = extension.begin();
         character != extension.end(); ++character) {
        *character = static_cast<char>(
            std::tolower(static_cast<unsigned char>(*character)));
    }
    return extension;
}

std::string diskFormatForName(const std::string& name) {
    const std::string extension = lowerExtension(name);
    if (extension == ".qcow2") return "qcow2";
    if (extension == ".qcow") return "qcow";
    if (extension == ".vmdk") return "vmdk";
    if (extension == ".vdi") return "vdi";
    if (extension == ".vhdx") return "vhdx";
    if (extension == ".img" || extension == ".raw") return "raw";
    return "";
}

std::string diskImageExtensionForFormat(const std::string& format) {
    if (format == "qcow2") return ".qcow2";
    if (format == "raw") return ".raw";
    if (format == "qcow") return ".qcow";
    if (format == "vmdk") return ".vmdk";
    if (format == "vdi") return ".vdi";
    if (format == "vhdx") return ".vhdx";
    return "";
}

bool normalizeDiskImageSize(const std::string& size, std::string& normalized) {
    if (size.empty()) return false;
    std::string::size_type digitsEnd = size.size();
    char unit = 'G';
    const char last = static_cast<char>(
        std::toupper(static_cast<unsigned char>(size[digitsEnd - 1])));
    if (last == 'M' || last == 'G') {
        unit = last;
        --digitsEnd;
    }
    if (digitsEnd == 0) return false;

    unsigned long long amount = 0;
    for (std::string::size_type index = 0; index < digitsEnd; ++index) {
        const unsigned char character =
            static_cast<unsigned char>(size[index]);
        if (!std::isdigit(character)) return false;
        const unsigned int digit = character - '0';
        if (amount > (std::numeric_limits<unsigned long long>::max() - digit) / 10) {
            return false;
        }
        amount = amount * 10 + digit;
    }
    if (amount == 0 ||
        (unit == 'M' && amount > 1048576) ||
        (unit == 'G' && amount > 1024)) return false;

    normalized = std::to_string(amount) + unit;
    return true;
}

bool listImageDirectory(const std::string& directory, bool isoOnly,
                        JSONElement& images, const std::string& arrayName) {
    DIR *handle = opendir(directory.c_str());
    if (handle == nullptr) return false;

    std::vector<std::string> names;
    struct dirent *entry;
    while ((entry = readdir(handle)) != nullptr) {
        const std::string name(entry->d_name);
        if (!validImageBasename(name)) continue;
        const std::string path = normalizedDirectory(directory) + "/" + name;
        struct stat info;
        if (lstat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) continue;
        const std::string extension = lowerExtension(name);
        if (isoOnly ? extension != ".iso" : diskFormatForName(name).empty()) continue;
        names.push_back(name);
    }
    closedir(handle);
    std::sort(names.begin(), names.end());

    for (std::vector<std::string>::const_iterator name = names.begin();
         name != names.end(); ++name) {
        JSONParse image;
        image.AddObject("name", *name);
        image.AddObject("path", normalizedDirectory(directory) + "/" + *name);
        image.AddObject("format", isoOnly ? "raw" : diskFormatForName(*name));
        struct stat info;
        const std::string path = normalizedDirectory(directory) + "/" + *name;
        if (stat(path.c_str(), &info) == 0)
            image.AddObject("size_bytes", static_cast<int64_t>(info.st_size));
        image.AddObject("can_delete", isoOnly ? 0 : 1);
        images.SetAddArrayEscaped(arrayName, image.ToString());
    }
    return true;
}

struct FileRename {
    std::string from;
    std::string to;
};

bool renameManagedDiskFiles(std::list<QEMU>& machines,
                            std::vector<FileRename>& renames) {
    const std::string diskDirectory = normalizedDirectory(config.GetVMDiskPath());
    for (std::list<QEMU>::iterator machine = machines.begin();
         machine != machines.end(); ++machine) {
        JSONParse root = *machine->getConfig();
        std::string vmName;
        if (!root.GetValueString("name", &vmName)) return false;
        const std::string newPrefix = safeDiskPrefix(vmName);
        std::list<std::string> serializedDisks;
        bool changed = false;
        JSONParse disk;
        for (int index = 0; root.GetObjectIdx("diskImages", index, &disk); ++index) {
            int managed = 0;
            std::string owner;
            std::string oldPath;
            disk.GetValueInt("managed", &managed);
            disk.GetValueString("managed_owner", &owner);
            if (managed == 1 && !owner.empty() && owner != vmName) {
                if (!disk.GetValueString("path", &oldPath)) return false;
                const std::string basename = oldPath.substr(oldPath.find_last_of('/') + 1);
                const std::string oldPrefix = safeDiskPrefix(owner);
                if (oldPath != diskDirectory + "/" + basename ||
                    basename.compare(0, oldPrefix.size(), oldPrefix) != 0 ||
                    basename.compare(oldPrefix.size(), 6, "-disk-") != 0) return false;

                const std::string newName =
                    newPrefix + basename.substr(oldPrefix.size());
                const std::string newPath = diskDirectory + "/" + newName;
                if (newPath != oldPath) {
                    struct stat sourceInfo;
                    if (lstat(oldPath.c_str(), &sourceInfo) != 0 ||
                        !S_ISREG(sourceInfo.st_mode)) return false;
                    struct stat destinationInfo;
                    if (lstat(newPath.c_str(), &destinationInfo) == 0 ||
                        errno != ENOENT) return false;
                    for (std::list<QEMU>::iterator other = machines.begin();
                         other != machines.end(); ++other) {
                        if (other == machine) continue;
                        JSONParse attachedDisk;
                        for (int otherIndex = 0;
                             other->getConfig()->GetObjectIdx(
                                 "diskImages", otherIndex, &attachedDisk);
                             ++otherIndex) {
                            std::string attachedPath;
                            if (attachedDisk.GetValueString("path", &attachedPath) &&
                                attachedPath == oldPath) return false;
                        }
                    }
                    for (std::vector<FileRename>::const_iterator pending =
                             renames.begin(); pending != renames.end(); ++pending) {
                        if (pending->to == newPath) return false;
                    }
                    FileRename rename;
                    rename.from = oldPath;
                    rename.to = newPath;
                    renames.push_back(rename);
                    replaceStringValue(disk, "path", newPath);
                    replaceStringValue(disk, "name", newName);
                }
                replaceStringValue(disk, "managed_owner", vmName);
                changed = true;
            }
            serializedDisks.push_back(disk.ToString());
        }
        if (changed) {
            replaceConfigArray(root, "diskImages", serializedDisks);
            if (!machine->LoadConfig(&root)) return false;
        }
    }
    return true;
}

bool readDeletionPaths(JSONParse *request, std::vector<std::string>& paths) {
    JSONParse image;
    for (int index = 0; request != nullptr &&
         request->GetObjectIdx("delete_images", index, &image); ++index) {
        std::string name;
        if (!image.GetValueString("name", &name) || !validImageBasename(name)) {
            return false;
        }
        const std::string path =
            normalizedDirectory(config.GetVMDiskPath()) + "/" + name;
        for (std::vector<std::string>::const_iterator existing = paths.begin();
             existing != paths.end(); ++existing) {
            if (*existing == path) return false;
        }
        paths.push_back(path);
    }
    return true;
}

bool canDeleteDisks(const std::vector<std::string>& paths,
                    std::list<QEMU>& updatedMachines) {
    const std::string diskDirectory = normalizedDirectory(config.GetVMDiskPath()) + "/";
    for (std::vector<std::string>::const_iterator path = paths.begin();
         path != paths.end(); ++path) {
        if (path->compare(0, diskDirectory.size(), diskDirectory) != 0) return false;
        struct stat info;
        if (lstat(path->c_str(), &info) != 0 || !S_ISREG(info.st_mode)) return false;

        for (std::list<QEMU>::iterator machine = updatedMachines.begin();
             machine != updatedMachines.end(); ++machine) {
            JSONParse disk;
            for (int index = 0;
                 machine->getConfig()->GetObjectIdx("diskImages", index, &disk);
                 ++index) {
                std::string attachedPath;
                if (disk.GetValueString("path", &attachedPath) &&
                    attachedPath == *path) return false;
            }
        }
        for (std::list<QEMU>::iterator machine = qemus.begin();
             machine != qemus.end(); ++machine) {
            if (!machine->IsRunning()) continue;
            JSONParse disk;
            for (int index = 0;
                 machine->getConfig()->GetObjectIdx("diskImages", index, &disk);
                 ++index) {
                std::string attachedPath;
                if (disk.GetValueString("path", &attachedPath) &&
                    attachedPath == *path) return false;
            }
        }
    }
    return true;
}

bool stageDiskDeletions(const std::vector<std::string>& paths,
                        std::vector<FileRename>& staged) {
    for (std::vector<std::string>::const_iterator path = paths.begin();
         path != paths.end(); ++path) {
        FileRename rename;
        rename.from = *path;
        rename.to = *path + ".qemuwebgui-delete-" + std::to_string(getpid());
        struct stat info;
        if (lstat(rename.to.c_str(), &info) == 0 || errno != ENOENT ||
            std::rename(rename.from.c_str(), rename.to.c_str()) != 0) return false;
        staged.push_back(rename);
    }
    return true;
}

bool rollbackFileRenames(const std::vector<FileRename>& renames) {
    bool success = true;
    for (std::vector<FileRename>::const_reverse_iterator rename = renames.rbegin();
         rename != renames.rend(); ++rename) {
        if (std::rename(rename->to.c_str(), rename->from.c_str()) != 0) {
            debugerror("Could not restore disk image '%s' to '%s'.\n",
                       rename->to.c_str(), rename->from.c_str());
            success = false;
        }
    }
    return success;
}

} // namespace

MacAddressManager::MacAddressManager() {
}

MacAddressManager::~MacAddressManager() {
}

bool MacAddressManager::LoadData(JSONParse *data) {
    if (data == nullptr) return false;
    std::list<mac_address_data> loaded;
    JSONParse entry;
    for (int index = 0; data->GetObjectIdx("macAddresses", index, &entry); ++index) {
        mac_address_data address;
        if (!entry.GetValueString("vmName", &address.vmName) ||
            address.vmName.empty() ||
            !entry.GetValueString("macAddress", &address.macaddress) ||
            address.macaddress.empty()) return false;
        for (std::list<mac_address_data>::const_iterator existing = loaded.begin();
             existing != loaded.end(); ++existing) {
            if (existing->vmName == address.vmName ||
                existing->macaddress == address.macaddress) return false;
        }
        loaded.push_back(address);
    }
    usedMacAddresses.swap(loaded);
    return true;
}

JSONParse *MacAddressManager::getData() {
    static JSONParse data;
    JSONElement addresses;
    addresses.SetArray("macAddresses");
    for (std::list<mac_address_data>::const_iterator address = usedMacAddresses.begin();
         address != usedMacAddresses.end(); ++address) {
        JSONParse entry;
        entry.AddObject("vmName", address->vmName);
        entry.AddObject("macAddress", address->macaddress);
        addresses.SetAddArrayEscaped("macAddresses", entry.ToString());
    }
    data.Clear();
    data.AddObject(addresses);
    return &data;
}

bool MacAddressManager::AddMacAddress(const std::string& vmName,
                                      const std::string& macAddress) {
    if (vmName.empty() || macAddress.empty() || IsMacAddressUsed(macAddress)) {
        return false;
    }
    for (std::list<mac_address_data>::const_iterator address = usedMacAddresses.begin();
         address != usedMacAddresses.end(); ++address) {
        if (address->vmName == vmName) return false;
    }
    mac_address_data address;
    address.vmName = vmName;
    address.macaddress = macAddress;
    usedMacAddresses.push_back(address);
    return true;
}

bool MacAddressManager::RemoveMacAddress(const std::string& vmName) {
    for (std::list<mac_address_data>::iterator address = usedMacAddresses.begin();
         address != usedMacAddresses.end(); ++address) {
        if (address->vmName == vmName) {
            usedMacAddresses.erase(address);
            return true;
        }
    }
    return false;
}

bool MacAddressManager::IsMacAddressUsed(const std::string& macAddress) {
    for (std::list<mac_address_data>::const_iterator address = usedMacAddresses.begin();
         address != usedMacAddresses.end(); ++address) {
        if (address->macaddress == macAddress) return true;
    }
    return false;
}

std::string MacAddressManager::GenerateUniqueMacAddress(const std::string& vmName) {
    for (std::list<mac_address_data>::const_iterator address = usedMacAddresses.begin();
         address != usedMacAddresses.end(); ++address) {
        if (address->vmName == vmName) return address->macaddress;
    }
    std::random_device random;
    std::ostringstream candidate;
    do {
        const unsigned int suffix = random() & 0x00ffffff;
        candidate.str("");
        candidate.clear();
        candidate << "52:54:00:" << std::hex;
        candidate.width(2);
        candidate.fill('0');
        candidate << ((suffix >> 16) & 0xff) << ':';
        candidate.width(2);
        candidate << ((suffix >> 8) & 0xff) << ':';
        candidate.width(2);
        candidate << (suffix & 0xff);
    } while (IsMacAddressUsed(candidate.str()));

    const std::string address = candidate.str();
    AddMacAddress(vmName, address);
    return address;
}

QEMUNetworkInterface::QEMUNetworkInterface() {
}

QEMUNetworkInterface::~QEMUNetworkInterface() {
}

bool QEMUNetworkInterface::LoadConfig(JSONParse *interfaceConfig) {
    if (interfaceConfig == nullptr) return false;
    int index;
    std::string type;
    if (!readIndex(interfaceConfig, index) ||
        !readString(interfaceConfig, "type", type, true)) return false;
    if (type != "tap" && type != "vdeswitch" &&
        type != "user" && type != "custom") return false;

    std::string requiredValue;
    if (type == "tap" &&
        !readString(interfaceConfig, "ifname", requiredValue, true)) return false;
    if (type == "vdeswitch") {
        const bool hasSwitchName =
            interfaceConfig->GetValueString("switch_name", &requiredValue);
        if ((!hasSwitchName || requiredValue.empty()) &&
            !readString(interfaceConfig, "ifname", requiredValue, true)) return false;
        if (requiredValue.empty()) return false;
        if (hasSwitchName &&
            !isSafeName(requiredValue)) return false;
    }
    if (type == "custom" &&
        !readString(interfaceConfig, "additional_args", requiredValue, true)) return false;

    config.Set(interfaceConfig->ToString());
    return true;
}

JSONParse *QEMUNetworkInterface::getConfig() {
    return &config;
}

std::string QEMUNetworkInterface::GenerateQEMUArgument(int interfaceIndex) {
    int index;
    std::string type;
    if (!readIndex(&config, index) || !readString(&config, "type", type, true)) {
        return "";
    }
    if (type == "custom") {
        std::string custom;
        readString(&config, "additional_args", custom);
        return custom;
    }

    std::string model, modelargs, macAddress, interfaceName, switchName;
    std::string upScript, downScript;
    readString(&config, "model", model);
    readString(&config, "modelargs", modelargs);
    readString(&config, "macAddress", macAddress);
    readString(&config, "ifname", interfaceName);
    readString(&config, "switch_name", switchName);
    readString(&config, "upscript", upScript);
    readString(&config, "downscript", downScript);

    const std::string netdevId = "net" + std::to_string(interfaceIndex);
    std::ostringstream netdev;
    if (type == "tap") {
        netdev << "tap,id=" << netdevId << ",ifname=" << interfaceName;
        if (!upScript.empty()) netdev << ",script=" << upScript;
        if (!downScript.empty()) netdev << ",downscript=" << downScript;
    } else if (type == "vdeswitch") {
        if (!switchName.empty()) {
            interfaceName = ::config.GetDataDir() + "/vdeswitch/" + switchName;
        }
        netdev << "vde,id=" << netdevId << ",sock=" << interfaceName;
    } else if (type == "user") {
        netdev << "user,id=" << netdevId;
    } else {
        return "";
    }

    if (model.empty()) model = "virtio-net-pci";
    if (model == "virtio") model = "virtio-net-pci";
    std::ostringstream device;
    device << model << ",netdev=" << netdevId;
    if (!macAddress.empty()) device << ",mac=" << macAddress;
    if (!modelargs.empty()) device << ',' << modelargs;

    return quoteArgument("-netdev") + ' ' + quoteArgument(netdev.str()) +
        ' ' + quoteArgument("-device") + ' ' +
        quoteArgument(device.str());
}

QEMUDisk::QEMUDisk() {
}

QEMUDisk::~QEMUDisk() {
}

bool QEMUDisk::LoadConfig(JSONParse *diskConfig) {
    if (diskConfig == nullptr) return false;
    int index;
    if (!readIndex(diskConfig, index) || driveArgument(diskConfig, index).empty()) {
        return false;
    }
    config.Set(diskConfig->ToString());
    return true;
}

JSONParse *QEMUDisk::getConfig() {
    return &config;
}

std::string QEMUDisk::GenerateQEMUArgument() {
    int index;
    if (!readIndex(&config, index)) return "";
    const std::string argument = driveArgument(&config, index);
    if (argument.empty()) return "";

    std::string result = quoteArgument("-drive") + ' ' + quoteArgument(argument);
    std::string deviceModel;
    std::string deviceOptions;
    readString(&config, "device_model", deviceModel);
    readString(&config, "device_options", deviceOptions);
    if (!deviceModel.empty()) {
        if (!deviceOptions.empty()) deviceModel += ',' + deviceOptions;
        result += ' ' + quoteArgument("-device") + ' ' +
            quoteArgument(deviceModel);
    }
    return result;
}

QEMU::QEMU() {
    restartArmed = false;
    restartCount = 0;
}

QEMU::~QEMU() {
    if (runApp.IsPersistent()) runApp.Detach();
    else Terminate(::config.GetTerminateTimeout());
}

bool QEMU::LoadConfig(JSONParse *qemuConfig) {
    if (qemuConfig == nullptr) return false;
    std::string newName, newCommand, newArguments, newArchitecture;
    if (!readString(qemuConfig, "name", newName, true)) return false;
    if (!readString(qemuConfig, "architecture", newArchitecture) ||
        newArchitecture.empty()) newArchitecture = "x86_64";
    if (!isSafeName(newArchitecture)) return false;
    readString(qemuConfig, "cmd", newCommand);
    if (newCommand.empty()) {
        const std::string defaultCommand = ::config.GetCommandQEMU();
        const std::string systemPrefix = "qemu-system-";
        const std::string::size_type prefix =
            defaultCommand.rfind(systemPrefix);
        if (prefix == std::string::npos) {
            if (newArchitecture != "x86_64") return false;
            newCommand = defaultCommand;
        } else {
            newCommand = defaultCommand.substr(0, prefix + systemPrefix.size()) +
                newArchitecture;
        }
    }
    if (newCommand.empty()) return false;
    readString(qemuConfig, "additional_args", newArguments);
    int configuredMemory = 0;
    if (qemuConfig->GetValueInt("memory", &configuredMemory) &&
        (configuredMemory < 64 || configuredMemory > 1048576)) return false;
    int configuredCores = 0;
    if (qemuConfig->GetValueInt("cores", &configuredCores) &&
        (configuredCores < 1 || configuredCores > 256)) return false;

    std::list<QEMUNetworkInterface> newInterfaces;
    JSONParse entry;
    for (int index = 0;
         qemuConfig->GetObjectIdx("networkInterfaces", index, &entry); ++index) {
        QEMUNetworkInterface interface;
        if (!interface.LoadConfig(&entry)) return false;
        newInterfaces.push_back(interface);
    }
    std::list<QEMUDisk> newDisks;
    for (int index = 0;
         qemuConfig->GetObjectIdx("diskImages", index, &entry); ++index) {
        QEMUDisk disk;
        if (!disk.LoadConfig(&entry)) return false;
        newDisks.push_back(disk);
    }

    std::string newVideoArguments;
    std::string display;
    if (readString(qemuConfig, "display", display)) {
        if (display == "vnc") {
            int vncPort = 5900;
            qemuConfig->GetValueInt("vnc_port", &vncPort);
            if (vncPort < 5900 || vncPort > 5999) return false;
            int remoteVnc = 0;
            if (qemuConfig->GetValueInt("vnc_remote", &remoteVnc) &&
                remoteVnc != 0 && remoteVnc != 1) return false;

            std::string vncPassword;
            std::string vncPasswordId;
            readString(qemuConfig, "vnc_password", vncPassword);
            readString(qemuConfig, "vnc_password_id", vncPasswordId);
            if (remoteVnc && !vncPassword.empty()) {
                if (!validVncPassword(vncPassword) ||
                    !createVncPasswordFile(vncPassword, vncPasswordId)) {
                    return false;
                }
            } else if (remoteVnc && !vncPasswordId.empty() &&
                       !vncPasswordFileExists(vncPasswordId)) {
                return false;
            } else if (!remoteVnc &&
                       (!vncPassword.empty() || !vncPasswordId.empty())) {
                return false;
            }

            if (remoteVnc && !vncPasswordId.empty()) {
                std::string secretPath = vncPasswordPath(vncPasswordId);
                std::string escapedPath;
                for (std::string::const_iterator character = secretPath.begin();
                     character != secretPath.end(); ++character) {
                    if (*character == '\\' || *character == ',') {
                        escapedPath += '\\';
                    }
                    escapedPath += *character;
                }
                appendArgument(newVideoArguments, "-object");
                appendArgument(newVideoArguments,
                    "secret,id=vncpass,file=" + escapedPath);
            }
            appendArgument(newVideoArguments, "-vnc");
            appendArgument(newVideoArguments,
                std::string(remoteVnc ? "0.0.0.0:" : "127.0.0.1:") +
                std::to_string(vncPort - 5900) +
                (remoteVnc && !vncPasswordId.empty()
                    ? ",password-secret=vncpass" : ""));

            JSONParse storedConfig = *qemuConfig;
            removeConfigValue(storedConfig, "vnc_password");
            if (remoteVnc) {
                if (vncPasswordId.empty()) {
                    removeConfigValue(storedConfig, "vnc_password_id");
                } else {
                    replaceStringValue(storedConfig, "vnc_password_id",
                                       vncPasswordId);
                }
            } else {
                removeConfigValue(storedConfig, "vnc_remote");
                removeConfigValue(storedConfig, "vnc_password_id");
            }
            config.Set(storedConfig.ToString());
        } else if (display == "none") {
            newVideoArguments = "-display none";
            JSONParse storedConfig = *qemuConfig;
            removeConfigValue(storedConfig, "vnc_password");
            removeConfigValue(storedConfig, "vnc_remote");
            removeConfigValue(storedConfig, "vnc_password_id");
            config.Set(storedConfig.ToString());
        } else {
            return false;
        }
    } else {
        JSONParse videoDevice;
        if (qemuConfig->GetObject("videodev", &videoDevice)) {
            readString(&videoDevice, "args", newVideoArguments);
        }
        config.Set(qemuConfig->ToString());
    }
    name = newName;
    cmd = newCommand;
    args = newArguments;
    architecture = newArchitecture;
    vdev_args = newVideoArguments;
    networkInterfaces.swap(newInterfaces);
    diskImages.swap(newDisks);
    return true;
}

bool QEMU::Run() {
    if (cmd.empty() || runApp.IsRunning()) return false;
    restartCount = 0;
    const bool started = keepRunningOnExit()
        ? runApp.RunPersistent(cmd, GenerateQEMUArgs(),
            PersistentProcessStatePath(::config.GetDataDir(), "qemu:" + name))
        : runApp.Run(cmd, GenerateQEMUArgs());
    if (!started) return false;
    restartArmed = true;
    processStartedAt = std::chrono::steady_clock::now();
    return true;
}

void QEMU::Terminate() {
    restartArmed = false;
    runApp.Terminate();
}

bool QEMU::Terminate(int timeoutSeconds) {
    restartArmed = false;
    return runApp.Terminate(timeoutSeconds);
}

void QEMU::Kill() {
    restartArmed = false;
    runApp.Kill();
}

bool QEMU::IsRunning() {
    return runApp.IsRunning();
}

int QEMU::GetExitCode() {
    return runApp.GetExitCode();
}

bool QEMU::shouldStartOnApplicationStart() {
    int value = 0;
    return config.GetValueInt("start_on_application_start", &value) &&
        value != 0;
}

bool QEMU::keepRunningOnExit() {
    int value = 0;
    return config.GetValueInt("keep_running_on_exit", &value) && value != 0;
}

bool QEMU::AttachPersistentProcess() {
    if (!keepRunningOnExit() ||
        !runApp.AttachPersistent(PersistentProcessStatePath(
            ::config.GetDataDir(), "qemu:" + name))) return false;
    restartArmed = true;
    restartCount = 0;
    processStartedAt = std::chrono::steady_clock::now();
    return true;
}

void QEMU::Monitor() {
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
    int restartEnabled = 0;
    if (!config.GetValueInt("restart_on_failure", &restartEnabled) ||
        restartEnabled == 0 || restartCount >= 5) return;

    ++restartCount;
    const bool restarted = keepRunningOnExit()
        ? runApp.RunPersistent(cmd, GenerateQEMUArgs(),
            PersistentProcessStatePath(::config.GetDataDir(), "qemu:" + name))
        : runApp.Run(cmd, GenerateQEMUArgs());
    if (restarted) {
        restartArmed = true;
        processStartedAt = now;
    }
}

Buffer QEMU::GetStdOutBuffer() {
    return runApp.GetStdOutBuffer();
}

Buffer QEMU::GetStdErrBuffer() {
    return runApp.GetStdErrBuffer();
}

void QEMU::SetInterface(int index, JSONParse *interfaceConfig) {
    if (interfaceConfig == nullptr) return;
    QEMUNetworkInterface replacement;
    int replacementIndex;
    if (!replacement.LoadConfig(interfaceConfig) ||
        !readIndex(interfaceConfig, replacementIndex) ||
        replacementIndex != index) return;

    std::list<QEMUNetworkInterface> updated;
    std::list<std::string> serialized;
    bool replaced = false;
    for (std::list<QEMUNetworkInterface>::iterator current = networkInterfaces.begin();
         current != networkInterfaces.end(); ++current) {
        int currentIndex = -1;
        current->getConfig()->GetValueInt("idx", &currentIndex);
        if (currentIndex == index) {
            if (!replaced) {
                updated.push_back(replacement);
                serialized.push_back(replacement.getConfig()->ToString());
                replaced = true;
            }
        } else {
            updated.push_back(*current);
            serialized.push_back(current->getConfig()->ToString());
        }
    }
    if (!replaced) {
        updated.push_back(replacement);
        serialized.push_back(replacement.getConfig()->ToString());
    }
    networkInterfaces.swap(updated);
    replaceConfigArray(config, "networkInterfaces", serialized);
}

JSONParse QEMU::GetInterface(int index) {
    for (std::list<QEMUNetworkInterface>::iterator interface =
             networkInterfaces.begin();
         interface != networkInterfaces.end(); ++interface) {
        int configuredIndex = -1;
        interface->getConfig()->GetValueInt("idx", &configuredIndex);
        if (configuredIndex == index) return *interface->getConfig();
    }
    return JSONParse();
}

void QEMU::SetDisk(int index, JSONParse *diskConfig) {
    if (diskConfig == nullptr) return;
    QEMUDisk replacement;
    int replacementIndex;
    if (!replacement.LoadConfig(diskConfig) ||
        !readIndex(diskConfig, replacementIndex) ||
        replacementIndex != index) return;

    std::list<QEMUDisk> updated;
    std::list<std::string> serialized;
    bool replaced = false;
    for (std::list<QEMUDisk>::iterator current = diskImages.begin();
         current != diskImages.end(); ++current) {
        int currentIndex = -1;
        current->getConfig()->GetValueInt("idx", &currentIndex);
        if (currentIndex == index) {
            if (!replaced) {
                updated.push_back(replacement);
                serialized.push_back(replacement.getConfig()->ToString());
                replaced = true;
            }
        } else {
            updated.push_back(*current);
            serialized.push_back(current->getConfig()->ToString());
        }
    }
    if (!replaced) {
        updated.push_back(replacement);
        serialized.push_back(replacement.getConfig()->ToString());
    }
    diskImages.swap(updated);
    replaceConfigArray(config, "diskImages", serialized);
}

JSONParse QEMU::GetDisk(int index) {
    for (std::list<QEMUDisk>::iterator disk = diskImages.begin();
         disk != diskImages.end(); ++disk) {
        int configuredIndex = -1;
        disk->getConfig()->GetValueInt("idx", &configuredIndex);
        if (configuredIndex == index) return *disk->getConfig();
    }
    return JSONParse();
}

void QEMU::SetVideoDev(std::string newargs) {
    vdev_args = newargs;
}

std::string QEMU::GenerateQEMUCmd() {
    return cmd;
}

std::string QEMU::GenerateQEMUArgs() {
    std::string arguments;
    appendArgument(arguments, "-name");
    appendArgument(arguments, name);

    std::string machine;
    if (config.GetValueString("machine", &machine) && !machine.empty()) {
        appendArgument(arguments, "-machine");
        appendArgument(arguments, machine);
    }

    int value = 0;
    if (config.GetValueInt("memory", &value) && value > 0) {
        appendArgument(arguments, "-m");
        appendArgument(arguments, std::to_string(value));
    }
    if (config.GetValueInt("cores", &value) && value > 0) {
        appendArgument(arguments, "-smp");
        appendArgument(arguments, std::to_string(value));
    }
    if (config.GetValueInt("kvm_enabled", &value) && value != 0) {
        appendArgument(arguments, "-enable-kvm");
    }
    if (!vdev_args.empty()) {
        if (!arguments.empty()) arguments += ' ';
        arguments += vdev_args;
    }
    int interfaceIndex = 0;
    for (std::list<QEMUNetworkInterface>::iterator interface =
             networkInterfaces.begin();
         interface != networkInterfaces.end(); ++interface) {
        const std::string option =
            interface->GenerateQEMUArgument(interfaceIndex);
        if (!option.empty()) {
            if (!arguments.empty()) arguments += ' ';
            arguments += option;
            ++interfaceIndex;
        }
    }
    std::list<std::string> emittedControllers;
    for (std::list<QEMUDisk>::iterator disk = diskImages.begin();
         disk != diskImages.end(); ++disk) {
        std::string controller;
        disk->getConfig()->GetValueString("controller_device", &controller);
        if (!controller.empty() &&
            std::find(emittedControllers.begin(), emittedControllers.end(),
                      controller) == emittedControllers.end()) {
            appendArgument(arguments, "-device");
            appendArgument(arguments, controller);
            emittedControllers.push_back(controller);
        }
    }
    for (std::list<QEMUDisk>::iterator disk = diskImages.begin();
         disk != diskImages.end(); ++disk) {
        const std::string option = disk->GenerateQEMUArgument();
        if (!option.empty()) {
            if (!arguments.empty()) arguments += ' ';
            arguments += option;
        }
    }
    if (!args.empty()) {
        if (!arguments.empty()) arguments += ' ';
        arguments += args;
    }
    return arguments;
}

bool LoadQEMUs() {
    static bool loaded = false;
    if (loaded) return true;

    const std::string path = qemuConfigPath();
    struct stat fileInfo;
    if (stat(path.c_str(), &fileInfo) != 0) {
        if (errno != ENOENT) return false;
        loaded = true;
        return true;
    }

    std::ifstream input(path.c_str());
    if (!input.is_open()) return false;
    std::ostringstream contents;
    contents << input.rdbuf();
    JSONParse savedConfig(contents.str());
    std::list<QEMU> loadedMachines;
    if (!parseQEMUs(&savedConfig, loadedMachines)) return false;
    qemus.swap(loadedMachines);
    loaded = true;
    return true;
}

bool SetQEMUs(JSONParse *qemuConfig) {
    std::list<QEMU> updatedMachines;
    std::vector<std::string> deletePaths;
    std::vector<FileRename> managedRenames;
    std::vector<FileRename> stagedDeletions;
    std::vector<FileRename> performedRenames;
    if (!LoadQEMUs() ||
        !parseQEMUs(qemuConfig, updatedMachines) ||
        !canUpdatePersistentQEMUs(updatedMachines) ||
        !referencesConfiguredSwitches(updatedMachines) ||
        !hasUniqueVncPorts(updatedMachines) ||
        !readDeletionPaths(qemuConfig, deletePaths) ||
        !canDeleteDisks(deletePaths, updatedMachines) ||
        !renameManagedDiskFiles(updatedMachines, managedRenames)) return false;

    if (!stageDiskDeletions(deletePaths, stagedDeletions)) {
        rollbackFileRenames(stagedDeletions);
        return false;
    }
    for (std::vector<FileRename>::const_iterator rename = managedRenames.begin();
         rename != managedRenames.end(); ++rename) {
        if (std::rename(rename->from.c_str(), rename->to.c_str()) != 0) {
            rollbackFileRenames(performedRenames);
            rollbackFileRenames(stagedDeletions);
            return false;
        }
        performedRenames.push_back(*rename);
    }
    if (!saveQEMUs(updatedMachines)) {
        rollbackFileRenames(performedRenames);
        rollbackFileRenames(stagedDeletions);
        return false;
    }
    removeUnusedVncPasswordFiles(qemus, updatedMachines);
    applyQEMUs(updatedMachines);
    for (std::vector<FileRename>::const_iterator staged = stagedDeletions.begin();
         staged != stagedDeletions.end(); ++staged) {
        if (std::remove(staged->to.c_str()) != 0) {
            debugerror("Could not delete detached disk image '%s'.\n",
                       staged->from.c_str());
            return false;
        }
    }
    return true;
}

bool ControlQEMU(const std::string& name, bool start) {
    if (!LoadQEMUs() || name.empty()) return false;
    for (std::list<QEMU>::iterator machine = qemus.begin();
         machine != qemus.end(); ++machine) {
        std::string machineName;
        machine->getConfig()->GetValueString("name", &machineName);
        if (machineName != name) continue;
        if (start) return machine->Run();
        return machine->Terminate(config.GetTerminateTimeout());
    }
    return false;
}

void StartQEMUsOnApplicationStart() {
    if (!LoadQEMUs()) {
        debugerror("Could not load QEMU configurations at application startup.\n");
        return;
    }
    for (std::list<QEMU>::iterator machine = qemus.begin();
         machine != qemus.end(); ++machine) {
        if (machine->keepRunningOnExit() &&
            machine->AttachPersistentProcess()) continue;
        if (machine->shouldStartOnApplicationStart() && !machine->Run()) {
            debugerror("Could not autostart QEMU machine.\n");
        }
    }
}

void MonitorQEMUs() {
    if (!LoadQEMUs()) return;
    for (std::list<QEMU>::iterator machine = qemus.begin();
         machine != qemus.end(); ++machine) {
        machine->Monitor();
    }
}

bool GetQEMUImages(JSONParse *response) {
    if (response == nullptr) return false;
    JSONElement disks;
    JSONElement isos;
    disks.SetArray("disk_images");
    isos.SetArray("isos");
    if (!listImageDirectory(config.GetVMDiskPath(), false, disks, "disk_images") ||
        !listImageDirectory(config.GetVMISOPath(), true, isos, "isos")) return false;
    response->Clear();
    response->AddObject(disks);
    response->AddObject(isos);
    return true;
}

bool GetQEMUArchitectures(JSONParse *response) {
    if (response == nullptr) return false;
    DIR *handle = opendir("/usr/bin");
    if (handle == nullptr) return false;

    const std::string prefix = "qemu-system-";
    std::vector<std::string> architectures;
    struct dirent *entry;
    while ((entry = readdir(handle)) != nullptr) {
        const std::string name(entry->d_name);
        if (name.compare(0, prefix.size(), prefix) != 0) continue;
        const std::string architecture = name.substr(prefix.size());
        if (!isSafeName(architecture)) continue;

        const std::string path = "/usr/bin/" + name;
        struct stat info;
        if (stat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode) ||
            access(path.c_str(), X_OK) != 0) continue;
        architectures.push_back(architecture);
    }
    closedir(handle);
    std::sort(architectures.begin(), architectures.end());
    architectures.erase(std::unique(architectures.begin(), architectures.end()),
                        architectures.end());

    JSONElement result;
    result.SetArray("architectures");
    for (std::vector<std::string>::const_iterator architecture =
             architectures.begin();
         architecture != architectures.end(); ++architecture) {
        result.SetAddArrayEscaped("architectures", "\"" + *architecture + "\"");
    }
    response->Clear();
    response->AddObject(result);
    return true;
}

bool GetQEMUMachines(const std::string& architecture, JSONParse *response) {
    if (response == nullptr || !isSafeName(architecture)) return false;
    const std::string command = "/usr/bin/qemu-system-" + architecture;
    struct stat info;
    if (stat(command.c_str(), &info) != 0 || !S_ISREG(info.st_mode) ||
        access(command.c_str(), X_OK) != 0) return false;

    RunApp scanner;
    if (!scanner.Run(command, "-machine help")) return false;
    const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (scanner.IsRunning() &&
           std::chrono::steady_clock::now() < deadline) {
        scanner.GetStdOutBuffer();
        scanner.GetStdErrBuffer();
        usleep(10000);
    }
    if (scanner.IsRunning()) {
        scanner.Terminate(1);
        return false;
    }
    Buffer output = scanner.GetStdOutBuffer();
    scanner.GetStdErrBuffer();
    if (scanner.GetExitCode() != 0 || output.getSize() == 0) return false;

    struct MachineOption {
        std::string name;
        std::string description;
        bool isDefault;
    };
    std::vector<MachineOption> machines;
    const std::string machineHelp(output.getData(), output.getSize());
    std::istringstream lines(machineHelp);
    std::string line;
    while (std::getline(lines, line)) {
        if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
        std::string::size_type first = line.find_first_not_of(" \t");
        if (first == std::string::npos) continue;
        line.erase(0, first);
        if (line.compare(0, 18, "Supported machines") == 0) continue;

        const std::string::size_type separator = line.find_first_of(" \t");
        MachineOption machine;
        machine.name = separator == std::string::npos
            ? line : line.substr(0, separator);
        if (separator != std::string::npos) {
            const std::string::size_type descriptionStart =
                line.find_first_not_of(" \t", separator);
            machine.description = descriptionStart == std::string::npos
                ? "" : line.substr(descriptionStart);
        }
        machine.isDefault = false;
        const std::string defaultMarker = "(default)";
        const std::string::size_type marker =
            machine.description.rfind(defaultMarker);
        if (marker != std::string::npos &&
            machine.description.find_first_not_of(" \t",
                marker + defaultMarker.size()) == std::string::npos) {
            machine.isDefault = true;
            machine.description.erase(marker);
            while (!machine.description.empty() &&
                   std::isspace(static_cast<unsigned char>(
                       machine.description[machine.description.size() - 1]))) {
                machine.description.erase(machine.description.size() - 1);
            }
        }
        machines.push_back(machine);
    }
    if (machines.empty()) return false;
    std::stable_partition(machines.begin(), machines.end(),
        [](const MachineOption& machine) { return machine.isDefault; });

    JSONElement result;
    result.SetArray("machines");
    for (std::vector<MachineOption>::const_iterator machine = machines.begin();
         machine != machines.end(); ++machine) {
        JSONParse machineInfo;
        addJsonString(machineInfo, "name", machine->name);
        addJsonString(machineInfo, "description", machine->description);
        machineInfo.AddObject("isDefault", machine->isDefault ? 1 : 0);
        result.SetAddArrayEscaped("machines", machineInfo.ToString());
    }
    response->Clear();
    response->AddObject(result);
    return true;
}

bool GetQEMUDiskImages(JSONParse *response) {
    if (response == nullptr) return false;
    JSONElement disks;
    disks.SetArray("disk_images");
    if (!listImageDirectory(config.GetVMDiskPath(), false, disks, "disk_images"))
        return false;
    response->Clear();
    response->AddObject(disks);
    return true;
}

bool DeleteQEMUDisk(const std::string& name) {
    if (!validImageBasename(name) || diskFormatForName(name).empty() ||
        !LoadQEMUs()) return false;

    JSONElement machines;
    machines.SetArray("machines");
    for (std::list<QEMU>::iterator machine = qemus.begin();
         machine != qemus.end(); ++machine) {
        machines.SetAddArrayEscaped(
            "machines", machine->getConfig()->ToString());
    }

    JSONParse disk;
    disk.AddObject("name", name);
    JSONElement images;
    images.SetArray("delete_images");
    images.SetAddArrayEscaped("delete_images", disk.ToString());

    JSONParse request;
    request.AddObject(machines);
    request.AddObject(images);
    return SetQEMUs(&request);
}

bool CopyQEMUDisk(const std::string& name, const std::string& copyName) {
    if (!validImageBasename(name) || !validImageBasename(copyName) ||
        name == copyName) return false;
    const std::string format = diskFormatForName(name);
    if (format.empty() || diskFormatForName(copyName) != format ||
        !LoadQEMUs()) return false;

    for (std::list<QEMU>::iterator machine = qemus.begin();
         machine != qemus.end(); ++machine) {
        if (machine->IsRunning()) return false;
    }

    const std::string directory = normalizedDirectory(config.GetVMDiskPath());
    const std::string sourcePath = directory + "/" + name;
    struct stat sourceInfo;
    if (lstat(sourcePath.c_str(), &sourceInfo) != 0 ||
        !S_ISREG(sourceInfo.st_mode)) return false;

    const std::string destinationPath = directory + "/" + copyName;

    const int destinationFd = open(destinationPath.c_str(),
                                   O_WRONLY | O_CREAT | O_EXCL,
                                   S_IRUSR | S_IWUSR);
    if (destinationFd < 0) return false;
    if (close(destinationFd) != 0) {
        std::remove(destinationPath.c_str());
        return false;
    }

    RunApp imageCopier;
    const std::string arguments = "convert -f " + format + " -O " + format +
        " " + quoteArgument(sourcePath) + " " + quoteArgument(destinationPath);
    if (!imageCopier.Run("qemu-img", arguments)) {
        std::remove(destinationPath.c_str());
        return false;
    }
    const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (imageCopier.IsRunning() &&
           std::chrono::steady_clock::now() < deadline) {
        usleep(10000);
    }
    if (imageCopier.IsRunning()) {
        imageCopier.Terminate(config.GetTerminateTimeout());
        std::remove(destinationPath.c_str());
        return false;
    }
    if (imageCopier.GetExitCode() != 0) {
        std::remove(destinationPath.c_str());
        return false;
    }

    return true;
}

bool RenameQEMUDisk(const std::string& name, const std::string& newName) {
    if (!validImageBasename(name) || !validImageBasename(newName) ||
        name == newName) return false;
    const std::string format = diskFormatForName(name);
    if (format.empty() || diskFormatForName(newName) != format ||
        !LoadQEMUs()) return false;

    const std::string directory = normalizedDirectory(config.GetVMDiskPath());
    const std::string sourcePath = directory + "/" + name;
    const std::string destinationPath = directory + "/" + newName;
    struct stat sourceInfo;
    if (lstat(sourcePath.c_str(), &sourceInfo) != 0 ||
        !S_ISREG(sourceInfo.st_mode)) return false;

    for (std::list<QEMU>::iterator machine = qemus.begin();
         machine != qemus.end(); ++machine) {
        JSONParse disk;
        for (int index = 0;
             machine->getConfig()->GetObjectIdx("diskImages", index, &disk);
             ++index) {
            std::string attachedPath;
            if (disk.GetValueString("path", &attachedPath) &&
                attachedPath == sourcePath) return false;
        }
    }

    if (link(sourcePath.c_str(), destinationPath.c_str()) != 0) return false;
    if (unlink(sourcePath.c_str()) != 0) {
        std::remove(destinationPath.c_str());
        return false;
    }
    return true;
}

bool GetQEMUISOImages(JSONParse *response) {
    if (response == nullptr) return false;
    JSONElement isos;
    isos.SetArray("isos");
    if (!listImageDirectory(config.GetVMISOPath(), true, isos, "isos"))
        return false;
    response->Clear();
    response->AddObject(isos);
    return true;
}

bool CreateQEMUDisk(const std::string& vmName, int diskIndex,
                    const std::string& size, const std::string& format,
                    JSONParse *createdDisk) {
    std::string normalizedSize;
    const std::string extension = diskImageExtensionForFormat(format);
    if (createdDisk == nullptr || vmName.empty() ||
        diskIndex < 0 || diskIndex > 255 ||
        extension.empty() || !normalizeDiskImageSize(size, normalizedSize)) {
        return false;
    }

    const std::string directory = normalizedDirectory(config.GetVMDiskPath());
    const std::string prefix = safeDiskPrefix(vmName) + "-disk-" +
        std::to_string(diskIndex);
    std::string filename;
    std::string path;
    for (int suffix = 0; suffix < 1000; ++suffix) {
        filename = prefix;
        if (suffix > 0) filename += "-" + std::to_string(suffix);
        filename += extension;
        path = directory + "/" + filename;
        struct stat info;
        if (lstat(path.c_str(), &info) != 0) {
            if (errno == ENOENT) break;
            return false;
        }
        path.clear();
    }
    if (path.empty()) return false;

    RunApp imageCreator;
    const std::string arguments = "create -f " + format + " " +
        quoteArgument(path) + " " + normalizedSize;
    if (!imageCreator.Run("qemu-img", arguments)) return false;
    const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (imageCreator.IsRunning() &&
           std::chrono::steady_clock::now() < deadline) {
        usleep(10000);
    }
    if (imageCreator.IsRunning()) {
        imageCreator.Terminate(config.GetTerminateTimeout());
        std::remove(path.c_str());
        return false;
    }
    if (imageCreator.GetExitCode() != 0) {
        std::remove(path.c_str());
        return false;
    }

    createdDisk->Clear();
    createdDisk->AddObject("name", filename);
    createdDisk->AddObject("path", path);
    createdDisk->AddObject("format", format);
    createdDisk->AddObject("size", normalizedSize);
    if (normalizedSize[normalizedSize.size() - 1] == 'G') {
        int sizeGiB = 0;
        for (std::string::size_type index = 0;
             index + 1 < normalizedSize.size(); ++index) {
            sizeGiB = sizeGiB * 10 + normalizedSize[index] - '0';
        }
        createdDisk->AddObject("size_gib", sizeGiB);
    }
    createdDisk->AddObject("device", "virtio");
    createdDisk->AddObject("managed", 1);
    createdDisk->AddObject("managed_owner", vmName);
    return true;
}

bool ResizeQEMUDisk(const std::string& name, int sizeGiB) {
    if (!validImageBasename(name) || diskFormatForName(name).empty() ||
        sizeGiB < 1 || sizeGiB > 1024 || !LoadQEMUs()) return false;

    const std::string directory = normalizedDirectory(config.GetVMDiskPath());
    const std::string path = directory + "/" + name;
    struct stat info;
    if (lstat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) return false;

    for (std::list<QEMU>::iterator machine = qemus.begin();
         machine != qemus.end(); ++machine) {
        if (machine->IsRunning()) return false;
    }

    RunApp imageResizer;
    const std::string arguments = "resize " + quoteArgument(path) + " " +
        std::to_string(sizeGiB) + "G";
    if (!imageResizer.Run("qemu-img", arguments)) return false;
    const std::chrono::steady_clock::time_point deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (imageResizer.IsRunning() &&
           std::chrono::steady_clock::now() < deadline) {
        usleep(10000);
    }
    if (imageResizer.IsRunning()) {
        imageResizer.Terminate(config.GetTerminateTimeout());
        return false;
    }
    return imageResizer.GetExitCode() == 0;
}
