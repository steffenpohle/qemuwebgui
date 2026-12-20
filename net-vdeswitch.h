#ifndef _NET_VDESWITCH_H_
#define _NET_VDESWITCH_H_

#include <UDPTCPNetwork.h>
#include <chrono>
#include <list>
#include <string>
#include "runapp.h"
#include "buffer.h"

/*

Sample on how to start these applications, the directorys needed to be changed laster to the application DATA_DIR

/bin/vde_switch -d -sock /var/run/vde-stp.ctl -g vde2-net -m 660 --mgmtgroup vde2-net --mgmtmode 660 -M /var/run/vde-stp.ctl/mgmt
/bin/vde_switch -d -sock /var/run/vde-kpp.ctl -g vde2-net -m 660 --mgmtgroup vde2-net --mgmtmode 660 -M /var/run/vde-kpp.ctl/mgmt
dpipe -d vde_plug /var/run/vde-stp.ctl = ssh vdeswitch@10.1.1.2 vde_plug

the management socket should be inside the socket directory, so that it can be used by other applications to control the switch.
Also the socket directory should be created by the application, and the socket interface should be put to DATA_DIR vdeswitch/switchname

the socket interface should be put to DATA_DIR vdeswitch/switchname
sample config:
==============
    "vdeswitch": { 
        name: "vdeswitch", 
        cmd: "/usr/bin/vdeswitch",
        plugs: [ { name: "ssh_tunnel", cmd: "dpipe", args: "-d vde_plug %VDESWITCH_DIR% = ssh vdeswitch@10.1.1.2 vde_plug" },
                 { name: "tap0", type: "vde_plug2tap", tap_interface: "tap0" } ],
        args: ""
    }
*/


class VDEPlugs {
public:
    // Creates an unconfigured plug.
    VDEPlugs();
    // Stops the plug process before destruction.
    ~VDEPlugs();

    // Loads the plug name, executable, and optional arguments from a JSON object.
    // Input: config is the JSON object; output: true on valid required fields.
    bool LoadConfig(JSONParse *config);

    // Starts the configured plug; output is true if startup succeeds.
    bool Run(const std::string& persistentStatePath = "");
    // Immediately kills the plug; output is true if it is stopped.
    bool Kill();
    // Sends SIGTERM, then force-kills after timeoutSeconds if still running.
    bool Terminate(int timeoutSeconds);
    // Reports whether the plug process is running.
    bool isRunning();
    // Returns the plug process exit code, or -1 while it is not yet available.
    int getExitCode() { return runApp.GetExitCode(); }
    // Returns a copy of the plug's standard output buffer.
    Buffer getStdOutBuffer() { return runApp.GetStdOutBuffer(); }
    // Returns a copy of the plug's standard error buffer.
    Buffer getStdErrBuffer() { return runApp.GetStdErrBuffer(); }
private:
    std::string name;
    std::string type;
    std::string cmd;
    std::string args;
    std::string tapInterface;
    std::string vdeSwitchDir;
    std::string peerSwitchName;
    std::string sshHost;
    std::string sshUser;
    std::string remoteSocket;
    int sshPort;
    RunApp runApp;
    friend class VDESwitch;
};


class VDESwitch {
public:
    // Creates an unconfigured switch.
    VDESwitch();
    // Stops plug processes and the switch process before destruction.
    ~VDESwitch();

    // Loads switch and plug settings from a JSON object.
    // Input: config is the switch JSON object; output: true if valid and loaded.
    bool LoadConfig(JSONParse *config);
    // Returns a pointer to this switch's loaded configuration.
    JSONParse *getConfig() { return &config; }
    // Starts the configured switch process; returns false if startup fails.
    bool Run();
    // Starts the switch process without starting its plugs.
    bool Run(bool startPlugs);
    // Reports whether this switch should be started with the application.
    bool shouldStartOnApplicationStart() const { return startOnApplicationStart; }
    bool keepRunningOnExit() const { return keepRunningOnExitValue; }
    void AttachPersistentProcesses();
    bool hasRunningProcesses();
    // Restarts the switch after unexpected exits, up to five times.
    void Monitor();
    int getRestartCount() const { return restartCount; }
    // Stops all plugs and the switch, force-killing any process past the timeout.
    bool Terminate(int timeoutSeconds);
    // Reports whether the switch process is running.
    bool isRunning();
    // Returns the switch process exit code, or -1 while it is not yet available.
    int getExitCode() { return runApp.GetExitCode(); }
    // Returns a copy of the switch's standard output buffer.
    Buffer getStdOutBuffer() { return runApp.GetStdOutBuffer(); }
    // Returns a copy of the switch's standard error buffer.
    Buffer getStdErrBuffer() { return runApp.GetStdErrBuffer(); }

    // Gets a named plug's standard output; returns an empty buffer if unknown.
    Buffer getPlugStdOutBuffer(std::string plugName);
    // Gets a named plug's standard error; returns an empty buffer if unknown.
    Buffer getPlugStdErrBuffer(std::string plugName);

    // Gets a named plug's exit code, or -1 if unknown or not yet available.
    int getPlugExitCode(std::string plugName);
    // Reports whether the named plug process is running.
    bool isPlugRunning(std::string plugName);
    // Starts a named plug; returns false if unknown or startup fails.
    bool runPlug(std::string plugName);
    // Immediately kills a named plug; returns false if unknown or still running.
    bool killPlug(std::string plugName);
    // Gracefully stops a named plug before force-killing it if needed.
    bool terminatePlug(std::string plugName);

private:
    bool startProcess();
    RunApp runApp;
    JSONParse config;
    std::list<VDEPlugs> plugs;
    std::string name;
    std::string cmd;
    std::string args;
    std::string vdeSwitchDir;
    bool startOnApplicationStart;
    bool keepRunningOnExitValue;
    bool restartArmed;
    bool restartOnFailure;
    int restartCount;
    std::chrono::steady_clock::time_point processStartedAt;
};

bool LoadVDESwitches();
bool SetVDESwitches(JSONParse *switchConfig);
bool ControlVDESwitch(const std::string& name, bool start);
bool ControlVDESwitchPlug(const std::string& switchName,
                          const std::string& plugName, bool start);
bool GetSSHPublicKey(std::string& publicKey);
bool CreateSSHKey(std::string& publicKey);
bool AddSSHHostKey(const std::string& host, int port,
                   const std::string& publicKey, std::string& error);
bool FetchSSHHostKey(const std::string& host, int port,
                     std::string& publicKey, std::string& error);
void StartVDESwitchesOnApplicationStart();
void MonitorVDESwitches();

#endif /* _NET_VDESWITCH_H_ */
