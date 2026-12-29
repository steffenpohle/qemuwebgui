#ifndef _QEMU_H_
#define _QEMU_H_

#include <chrono>

struct mac_address_data{
    std::string macaddress;
    std::string vmName;
};

class MacAddressManager {
public:
    MacAddressManager();
    ~MacAddressManager();
    bool LoadData(JSONParse *config);
    JSONParse *getData();
    bool AddMacAddress(const std::string& vmName, const std::string& macAddress);
    bool RemoveMacAddress(const std::string& vmName);
    bool IsMacAddressUsed(const std::string& macAddress);
    std::string GenerateUniqueMacAddress(const std::string& vmName);
private:
    std::list<mac_address_data> usedMacAddresses;
};


class QEMUNetworkInterface {
public:
    QEMUNetworkInterface();
    ~QEMUNetworkInterface();
    bool LoadConfig(JSONParse *config);
    JSONParse *getConfig();
    std::string GenerateQEMUArgument(int interfaceIndex);
private:
    JSONParse config;
};


class QEMUDisk {
public:
    QEMUDisk();
    ~QEMUDisk();
    bool LoadConfig(JSONParse *config);
    JSONParse *getConfig();
    std::string GenerateQEMUArgument();
private:
    JSONParse config;
};


/*
Sample Config File:
{
    "name": "qemu",
    "cmd": "/usr/bin/qemu-system-x86_64",
    "additional_args": "",
    "networkInterfaces": [
        {
            "idx": 0,
            "type": "tap",
            "ifname": "tap0",
            "model": "n2k",
            "modelargs": "irq=7",
            "macAddress": "52:54:00:12:34:56",
            "upscript": "/path/to/upscript.sh",
            "downscript": "/path/to/downscript.sh"
        },
        {
            "idx": 1,
            "type": "vdeswitch",
            "ifname": "vdeswitchname",
            "model": "virtio",
            "macAddress": "52:54:00:12:34:57",
        },
        {
            "idx": 2,
            "type": "user",
            "ifname": "user0",
            "macAddress": "52:54:00:12:34:58"
        },
        {
            "idx": 3,
            "type": "custom",
            "additional_args": "-nic none"
        }
    ],
    "diskImages": [
        {
            "idx": 0,
            "path": "/path/to/disk.img",
            "device": "hda0",
            "format": "qcow2"
        },
        {
            "idx": 1,
            "path": "/path/to/cdrom",
            "device": "cdrom",
            "format": "iso"
        }
    ],
    "videodev": { "args": "-display vnc=0:1 -vnc :1,password=off,websocket=on" },
    "kvm_enabled": 1,
    "start_on_application_start": 0,
    "restart_on_failure": 0,
    "memory": 2046,
    "cores": 2
}


*/

class QEMU {
public:
    QEMU();
    ~QEMU();
    bool LoadConfig(JSONParse *config);
    JSONParse *getConfig() { return &config; }

    bool Run();
    // Sends SIGTERM and returns without waiting for the process to exit.
    void Terminate();
    // Sends SIGTERM and force-kills the process if it exceeds the timeout.
    bool Terminate(int timeoutSeconds);
    // Immediately sends SIGKILL.
    void Kill();
    bool IsRunning();
    int GetExitCode();
    void Monitor();
    bool shouldStartOnApplicationStart();
    bool keepRunningOnExit();
    bool AttachPersistentProcess();
    int GetRestartCount() const { return restartCount; }

    Buffer GetStdOutBuffer();
    Buffer GetStdErrBuffer();

    void SetInterface(int idx, JSONParse *jp);
    JSONParse GetInterface(int idx);
    void SetDisk(int idx, JSONParse *jp);
    JSONParse GetDisk(int idx);
    void SetVideoDev (std::string newargs);
    std::string GetVideoDev() { return vdev_args; };
    std::string GenerateQEMUCmd();
    std::string GenerateQEMUArgs();
private:
    std::string name;
    std::string cmd;
    std::string vdev_args;
    std::string args;
    std::string architecture;
    RunApp runApp;
    JSONParse config;
    bool restartArmed;
    int restartCount;
    std::chrono::steady_clock::time_point processStartedAt;

    // the interfacetring will contain the configuration for this interface.
    std::list <QEMUNetworkInterface> networkInterfaces;
    std::list <QEMUDisk> diskImages;
};

bool LoadQEMUs();
bool SetQEMUs(JSONParse *qemuConfig);
bool ControlQEMU(const std::string& name, bool start);
void StartQEMUsOnApplicationStart();
void MonitorQEMUs();
bool GetQEMUArchitectures(JSONParse *response);
bool GetQEMUMachines(const std::string& architecture, JSONParse *response);
bool GetQEMUImages(JSONParse *response);
bool GetQEMUDiskImages(JSONParse *response);
bool GetQEMUISOImages(JSONParse *response);
bool DeleteQEMUDisk(const std::string& name);
bool CopyQEMUDisk(const std::string& name, const std::string& copyName);
bool RenameQEMUDisk(const std::string& name, const std::string& newName);
bool CreateQEMUDisk(const std::string& vmName, int diskIndex,
                    const std::string& size, const std::string& format,
                    JSONParse *createdDisk);
bool ResizeQEMUDisk(const std::string& name, int sizeGiB);

#endif
