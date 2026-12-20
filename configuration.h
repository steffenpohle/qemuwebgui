#ifndef _CONFIGURATION_H_
#define _CONFIGURATION_H_  

#include <string>
#include <UDPTCPNetwork.h>

class Configuration {
    private:
        int http_port;
        int https_port;
        int debug;
        std::string etc_dir;
        std::string data_dir;
        std::string service_user;
        std::string https_key;
        std::string https_crt;
        std::string user_file;
        std::string config_file;

        int terminate_timeout;

        std::string command_vdeswitch;
        std::string command_qemu;
        std::string vmiso_path;
        std::string vmdisk_path;

    public:
        Configuration();
        ~Configuration();
        int GetHttpPort() { return http_port; };
        int GetHttpsPort() { return https_port; };
        int GetDebug() { return debug; };
        void SetDebug(int enabled);
        int GetTerminateTimeout() { return terminate_timeout; };
        void ParseArguments(int argc, char **argv);
        void LoadConfig (std::string cfgfile);

        std::string GetServiceUser() { return service_user; };
        std::string GetHttpsKey() { return https_key; };
        std::string GetHttpsCrt() { return https_crt; };
        std::string GetEtcDir() { return etc_dir; };
        std::string GetDataDir() { return data_dir; };
        std::string Get_UserFile() { return user_file; };
        std::string GetCommandVDESwitch() { return command_vdeswitch; };
        std::string GetCommandQEMU() { return command_qemu; };
        std::string GetVMISOPath() { return vmiso_path; };
        std::string GetVMDiskPath() { return vmdisk_path; };
        
        void PrintConfiguration();
        JSONParse GetJSON();
};

#endif
