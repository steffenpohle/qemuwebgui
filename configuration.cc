
#include "config.h"
#include "configuration.h"

#include <UDPTCPNetwork.h>

/*
 * the configuration is set up with its defaults 
 * then loaded the configuration file /etc/qemuwebgui/qemuwebgui.conf
 * used the additional parameters and if here a new configuration file
 * is set it is loaded.
 */

Configuration::Configuration() {
    http_port = HTTP_PORT;
    https_port = HTTPS_PORT;
    debug = 0;
    service_user = SERVICE_USER;
    https_key = "ssl.key";
    https_crt = "ssl.crt";
    user_file = DATA_DIR "/users.json";
    data_dir = DATA_DIR;
    etc_dir = ETC_DIR;
    config_file = ETC_DIR "/qemuwebgui.conf";
    command_vdeswitch = COMMAND_VDESWITCH;
    command_qemu = COMMAND_QEMU;
    terminate_timeout = TERMINATE_TIMEOUT;
    vmiso_path = VMISO_PATH;
    vmdisk_path = VMDISK_PATH;

    LoadConfig(config_file);
};

Configuration::~Configuration() {

};

void Configuration::SetDebug(int enabled) {
    debug = enabled ? 1 : 0;
    debug_enable(debug);
};

JSONParse Configuration::GetJSON() {
    JSONParse jp;
    jp.AddObject("Version", VERSION);
    jp.AddObject("debug", debug);
    jp.AddObject("http_port", GetHttpPort());
    jp.AddObject("https_port", GetHttpsPort());
    jp.AddObject("https_key", GetHttpsKey());
    jp.AddObject("https_crt", GetHttpsCrt());
    jp.AddObject("data_dir", GetDataDir());
    jp.AddObject("terminate_timeout", GetTerminateTimeout());
    jp.AddObject("command_qemu", GetCommandQEMU());
    jp.AddObject("command_vdeswitch", GetCommandVDESwitch());
    jp.AddObject("vmdisk_path", GetVMDiskPath());
    jp.AddObject("vmiso_path", GetVMISOPath());
    return jp;
};


void Configuration::PrintConfiguration() {
    printf ("Current Configuration:\n");
    printf ("%s\n", GetJSON().ToString().c_str());
};


void Configuration::ParseArguments(int argc, char **argv) {
    int i;
    std::string newconfigfile = "";

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-c") && i + 1 < argc) {
			i++;
			newconfigfile = argv[i];
        }
		if (!strcmp(argv[i], "-printconfig")) {
            PrintConfiguration();
            exit (0);
		} else if (!strcmp(argv[i], "-v")) {
			debug = 1;
            debug_enable(1);
		} else if (!strcmp(argv[i], "-v0")) {
			debug = 0;
            debug_enable(0);
		} else if (!strcmp(argv[i], "-h")) {
			printf("-c configfile\tconfiguration file to load.\n");
			printf("-v\tdebuging enabled\n");
			printf("-v0\tdebuging disabled\n");
			exit(1);
		}
	}

    if (newconfigfile.length() > 0) LoadConfig (newconfigfile);
};


void Configuration::LoadConfig (std::string cfgfile) {
    JSONParse jp;
    int i;
    std::string s;

    //
    // save current language and set to default C
    std::string savedlocale = setlocale(LC_ALL, NULL);
    setlocale (LC_ALL, "C");

    // read from file
    if (jp.LoadFromFile(cfgfile) != 0) return;

    if (jp.GetValueInt("http_port", &i))                http_port = i;
    if (jp.GetValueInt("https_port", &i))               https_port = i;
    if (jp.GetValueString("https_key", &s))             https_key = s;
    if (jp.GetValueString("https_crt", &s))             https_crt = s;
    if (jp.GetValueString("data_dir", &s))              data_dir = s;
    if (jp.GetValueInt("terminate_timeout", &i))        terminate_timeout = i;
    if (jp.GetValueString("command_qemu", &s))          command_qemu = s;
    if (jp.GetValueString("command_vdeswitch", &s))     command_vdeswitch = s;
    if (jp.GetValueString("vmdisk_path", &s))           vmdisk_path = s;
    if (jp.GetValueString("vmiso_path", &s))            vmiso_path = s;
    //
    // restore language
    setlocale (LC_ALL, savedlocale.c_str());
}