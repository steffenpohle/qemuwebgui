#ifndef _QEMUWEBGUI_H_
#define _QEMUWEBGUI_H_

#include "configuration.h"
#include "net-vdeswitch.h"
#include "qemu.h"

extern Configuration config;
extern int isrunning;

extern std::list<VDESwitch> vdeSwitches;
extern std::list<QEMU> qemus;
extern MacAddressManager macAddrManager;

#endif