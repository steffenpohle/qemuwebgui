#ifndef __RUNAPP_H__
#define __RUNAPP_H__

#include <string>
#include "buffer.h"

std::string PersistentProcessStatePath(const std::string& dataDirectory,
                                       const std::string& key);

/*
 * RunApp class to run an application and give feedback if it is still running 
 * send and receive data from the application via standard input and output, and terminate the application if needed.
 */

class RunApp {
public:
    RunApp();
    ~RunApp();
    bool Run(const std::string& appPath, const std::string& args);
    bool RunPersistent(const std::string& appPath, const std::string& args,
                       const std::string& statePath);
    bool AttachPersistent(const std::string& statePath);
    bool IsPersistent() const { return !persistentStatePath.empty(); }
    void Detach();
    void Kill();
    void Terminate();
    bool Terminate(int timeoutSeconds);
    bool IsRunning();
    int GetExitCode();
    int ReadStdOut(char* buffer, int bufferSize);
    int ReadStdErr(char* buffer, int bufferSize);
    int WriteStdIn(const char* buffer, int bufferSize);
    Buffer GetStdOutBuffer();
    Buffer GetStdErrBuffer();
private:
    Buffer stdoutBuffer;
    Buffer stderrBuffer;
    int pid;
    int processGroupId;
    std::string persistentStatePath;
    int exitCode;
    int fd_stdin;
    int fd_stdout;
    int fd_stderr;

    bool RunInternal(const std::string& appPath, const std::string& args,
                     const std::string& statePath);
    void RemovePersistentState();
};

#endif // __RUNAPP_H__