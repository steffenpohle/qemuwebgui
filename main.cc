
#include <signal.h>
#include <string>
#include <list>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

#include "config.h"
#include "qemuwebgui.h"
#include "webserver.h"
#include "configuration.h"

#include <UDPTCPNetwork.h>

#define BUFFERSIZE 1024

static void sig_handler(int);							// signal handler
void sig_setup();

Configuration config;
int isrunning = 1;


std::list<VDESwitch> vdeSwitches;
std::list<QEMU> qemus;
MacAddressManager macAddrManager;

static bool ensureDirectoryExists(const std::string& path, const char* label) {
	struct stat path_info;
	if (stat(path.c_str(), &path_info) == 0) {
		if (!S_ISDIR(path_info.st_mode)) {
			fprintf(stderr, "Error: %s path '%s' is not a directory\n",
			        label, path.c_str());
			return false;
		}
		return true;
	}
	if (errno != ENOENT) {
		fprintf(stderr, "Error: cannot check %s path '%s': %s\n",
		        label, path.c_str(), strerror(errno));
		return false;
	}

	const std::string::size_type separator = path.find_last_of('/');
	if (separator != std::string::npos) {
		const std::string parent = separator == 0 ? "/" : path.substr(0, separator);
		if (!ensureDirectoryExists(parent, label)) return false;
	}

	if (mkdir(path.c_str(), 0755) != 0 && errno != EEXIST) {
		fprintf(stderr, "Error: cannot create %s directory '%s': %s\n",
		        label, path.c_str(), strerror(errno));
		return false;
	}
	if (stat(path.c_str(), &path_info) != 0) {
		fprintf(stderr, "Error: cannot check %s path '%s': %s\n",
		        label, path.c_str(), strerror(errno));
		return false;
	}
	if (!S_ISDIR(path_info.st_mode)) {
		fprintf(stderr, "Error: %s path '%s' is not a directory\n",
		        label, path.c_str());
		return false;
	}
	return true;
}

static bool checkDirectoryAccess(const std::string& path, const char* label,
                                 int mode, const char* permission) {
	struct stat path_info;
	if (stat(path.c_str(), &path_info) != 0) {
		fprintf(stderr, "Error: cannot check %s path '%s': %s\n",
		        label, path.c_str(), strerror(errno));
		return false;
	}
	if (!S_ISDIR(path_info.st_mode)) {
		fprintf(stderr, "Error: %s path '%s' is not a directory\n",
		        label, path.c_str());
		return false;
	}
	if (access(path.c_str(), mode) != 0) {
		fprintf(stderr, "Error: %s path '%s' is not %s: %s\n",
		        label, path.c_str(), permission, strerror(errno));
		return false;
	}
	return true;
}

//
// ************************************************************************************************
//
int main (int argc, char **argv) {
	printf("Application %s version %s starting ...\n\n", APP, VERSION);

	sig_setup();

	config.ParseArguments(argc, argv);

	isrunning = 1;

	if (!ensureDirectoryExists(config.GetVMDiskPath(), "VM disk") ||
	    !ensureDirectoryExists(config.GetVMISOPath(), "VM ISO")) return EXIT_FAILURE;

	const bool disk_path_valid = checkDirectoryAccess(
	    config.GetVMDiskPath(), "VM disk", W_OK | X_OK, "writable");
	const bool iso_path_valid = checkDirectoryAccess(
	    config.GetVMISOPath(), "VM ISO", R_OK | X_OK, "readable");
	if (!disk_path_valid || !iso_path_valid) return EXIT_FAILURE;

	//
	// autostart vde switched and qemus
	StartVDESwitchesOnApplicationStart();
	StartQEMUsOnApplicationStart();

	//
	// start webserver thread
    pthread_t thr_webserver;
    pthread_create(&thr_webserver, NULL, &webserver_thread, NULL);

	while (isrunning) {
		usleep (250000);
	}
	pthread_join(thr_webserver, NULL);
	return 0;
};


/****************************************************************************/

static void sig_handler(int sig) {
	if (signal (sig, sig_handler) == SIG_ERR) {
		fprintf (stderr, "%s:%d %s: signal error:%s\n", __FILE__, __LINE__, __FUNCTION__, strerror(errno));
		exit (-1);
	}
	fprintf (stdout, "%s:%d %s server exit :%d\n", __FILE__, __LINE__, __FUNCTION__, sig);
	isrunning = 0;
};


void sig_setup() {
		if (signal (SIGTERM, sig_handler) == SIG_ERR) {
		fprintf (stdout, "%s:%d %s: signal error:%s\n", __FILE__, __LINE__, __FUNCTION__, strerror(errno));
		exit (1);
	}

	if (signal (SIGINT, sig_handler) == SIG_ERR) {
		fprintf (stdout, "%s:%d %s: signal error:%s\n", __FILE__, __LINE__, __FUNCTION__, strerror(errno));
		exit (1);
	}

	if (signal (SIGUSR1, sig_handler) == SIG_ERR) {
		fprintf (stdout, "%s:%d %s: signal error:%s\n", __FILE__, __LINE__, __FUNCTION__, strerror(errno));
		exit (1);
	}

	if (signal (SIGHUP, sig_handler) == SIG_ERR) {
		fprintf (stdout, "%s:%d %s: signal error:%s\n", __FILE__, __LINE__, __FUNCTION__, strerror(errno));
		exit (1);
	}
}
