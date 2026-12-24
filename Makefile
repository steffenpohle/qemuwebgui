# .SILENT:

APP=qemuwebgui
DEPENDFILE=.depend
VERSION=0.0.8

#
# default configuration
#
PREFIX=/usr/local
BINDIR=$(PREFIX)/bin
SYSTEMD_UNIT_DIR=$(PREFIX)/lib/systemd/system
DATA_PATH=/var/lib/$(APP)
ETC_PATH=/etc/$(APP)
RUNDIR=/run/$(APP)
RUNPID=$(RUNDIR)/$(APP).pid
SERVICE_USER=qemuwebgui-service
HTTP_PORT=8084
HTTPS_PORT=8085
DESTDIR=

TERMINATE_TIMEOUT=5
COMMAND_VDESWITCH=/usr/bin/vdeswitch
COMMAND_QEMU=/usr/bin/qemu-system-x86_64
VMDISK_PATH=/VM/Disk
VMISO_PATH=/VM/ISO

#
#
#
WWW_FILES=$(shell find www -type f)
CXX=g++
CXXFLAGS= -pthread -ggdb -fPIC -Wall  -std=c++11 $(masterlibs) $(shell pkg-config --cflags libvncclient libpng)
LDFLAGS= -pthread -lm -lc -lUDPTCPNetwork -larchive $(shell pkg-config --libs libvncclient libpng)
#
#
#
OBJAPP= assets.obj configuration.o webserver.o webusers.o main.o inmemorytar.o inmemoryfile.o buffer.o runapp.o net-vdeswitch.o qemu.o webservervdeswitch.o webserverqemu.o webserverdisk.o webserveriso.o webservervnc.o
ARCH=$(shell uname -m)

all: dep $(OBJAPP) $(APP)

assets.obj: Makefile $(WWW_FILES)
	tar cvf assets.tar www/*
	echo $(ARCH)
ifeq ($(ARCH), x86_64)
	objcopy -I binary -O elf64-x86-64 -B i386:x86-64 assets.tar assets.obj
	objcopy --add-section .note.GNU-stack=/dev/null --set-section-flags .note.GNU-stack=noload,readonly assets.obj
else
	$(error Unbekannte Architektur: $(ARCH))
endif
	rm -rf assets.tar

install: $(OBJAPP) $(APP)
	install -d "$(DESTDIR)$(BINDIR)"
	install -m 0755 "$(APP)" "$(DESTDIR)$(BINDIR)/$(APP)"
	install -d "$(DESTDIR)$(ETC_PATH)"
	install -d "$(DESTDIR)$(DATA_PATH)"
	install -d "$(DESTDIR)$(RUNDIR)"
	install -d "$(DESTDIR)$(SYSTEMD_UNIT_DIR)"
	sed -e 's|@APP@|$(APP)|g' \
		-e 's|@BINDIR@|$(BINDIR)|g' \
		-e 's|@SERVICE_USER@|$(SERVICE_USER)|g' \
		-e 's|@DATA_PATH@|$(DATA_PATH)|g' \
		"$(APP).service.in" > "$(DESTDIR)$(SYSTEMD_UNIT_DIR)/$(APP).service"
	chmod 0644 "$(DESTDIR)$(SYSTEMD_UNIT_DIR)/$(APP).service"
	@set -e; \
	for file in *.conf.sample; do \
		if [ -f "$$file" ]; then install -m 0644 "$$file" "$(DESTDIR)$(ETC_PATH)/$$file"; fi; \
	done
	@if [ -f users.json ] && [ ! -e "$(DESTDIR)$(DATA_PATH)/users.json" ]; then \
		install -m 0600 users.json "$(DESTDIR)$(DATA_PATH)/users.json"; \
	fi
	@if [ -z "$(DESTDIR)" ]; then \
		id -u "$(SERVICE_USER)" >/dev/null 2>&1 || useradd --system --user-group --no-create-home --shell /bin/false "$(SERVICE_USER)"; \
		chown -R "$(SERVICE_USER):$(SERVICE_USER)" "$(ETC_PATH)" "$(DATA_PATH)" "$(RUNDIR)"; \
	fi
	@if [ -z "$(DESTDIR)" ] && [ -d /run/systemd/system ]; then \
		systemctl daemon-reload; \
	else \
		echo "Systemd unit installed; run 'systemctl daemon-reload' before enabling it."; \
	fi
	@echo "Enable and start the service with: systemctl enable --now $(APP).service"


uninstall:
	@if [ -z "$(DESTDIR)" ] && [ -d /run/systemd/system ]; then \
		if systemctl is-active --quiet "$(APP).service"; then systemctl stop "$(APP).service"; fi; \
		if systemctl is-enabled --quiet "$(APP).service"; then systemctl disable "$(APP).service"; fi; \
	fi
	@if [ -e "$(DESTDIR)$(BINDIR)/$(APP)" ] || [ -L "$(DESTDIR)$(BINDIR)/$(APP)" ]; then \
		rm -f "$(DESTDIR)$(BINDIR)/$(APP)"; \
	fi
	@if [ -e "$(DESTDIR)$(SYSTEMD_UNIT_DIR)/$(APP).service" ] || [ -L "$(DESTDIR)$(SYSTEMD_UNIT_DIR)/$(APP).service" ]; then \
		rm -f "$(DESTDIR)$(SYSTEMD_UNIT_DIR)/$(APP).service"; \
	fi
	@for dir in "$(DESTDIR)$(ETC_PATH)" "$(DESTDIR)$(DATA_PATH)" "$(DESTDIR)$(RUNDIR)"; do \
		if [ -d "$$dir" ]; then rmdir --ignore-fail-on-non-empty "$$dir"; fi; \
	done
	@if [ -z "$(DESTDIR)" ] && [ -d /run/systemd/system ]; then systemctl daemon-reload; fi
	@echo "Uninstall complete. These non-empty application folders were preserved; remove them manually if no longer needed:"
	@for dir in "$(DESTDIR)$(ETC_PATH)" "$(DESTDIR)$(DATA_PATH)" "$(DESTDIR)$(RUNDIR)"; do \
		if [ -d "$$dir" ]; then echo "  $$dir"; fi; \
	done
	@echo "This can include configuration and data files (for example, users.json)."
	
$(APP): $(OBJAPP) config.h
	$(CXX) $(OBJAPP) -o $@ $(LDFLAGS)

keygen:
	openssl req -x509 -sha256 -nodes -days 365 -newkey rsa:2048 -keyout ssl.key -out ssl.crt

config:
	echo "#ifndef _CONFIG_H_" > config.h
	echo "#define _CONFIG_H_" >> config.h
	echo "" >> config.h
	echo "#define APP \"$(APP)\"" >> config.h
	echo "#define VERSION \"$(VERSION)\"" >> config.h
	echo "" >> config.h
	echo "#define PREFIX \"$(PREFIX)\"" >> config.h
	echo "#define RUNPID \"$(RUNPID)\"" >> config.h
	echo "" >> config.h
	echo "#define ETC_DIR \"$(ETC_PATH)\"" >> config.h
	echo "#define DATA_DIR \"$(DATA_PATH)\"" >> config.h
	echo "" >> config.h
	echo "#define SERVICE_USER \"$(SERVICE_USER)\"" >> config.h
	echo "" >> config.h
	echo "#define HTTP_PORT $(HTTP_PORT)" >> config.h
	echo "#define HTTPS_PORT $(HTTPS_PORT)" >> config.h
	echo "" >> config.h
	echo "#define TERMINATE_TIMEOUT $(TERMINATE_TIMEOUT)" >> config.h
	echo "#define COMMAND_VDESWITCH \"$(COMMAND_VDESWITCH)\"" >> config.h
	echo "#define COMMAND_QEMU \"$(COMMAND_QEMU)\"" >> config.h
	echo "#define VMDISK_PATH \"$(VMDISK_PATH)\"" >> config.h
	echo "#define VMISO_PATH \"$(VMISO_PATH)\"" >> config.h
	echo "" >> config.h
	echo "#endif" >> config.h
	
rebuild: clean all

dep:
	$(CXX) -MM `ls *.cc` $(CXXFLAGS) > $(DEPENDFILE)

dist:
	mkdir $(APP)-$(VERSION)
#	cp -rf *.conf.sample $(APP)-$(VERSION)/
	cp -rf *.cc $(APP)-$(VERSION)/
	cp -rf *.h $(APP)-$(VERSION)/
	cp -rf *.md $(APP)-$(VERSION)/
	cp -rf Makefile $(APP)-$(VERSION)/
	cp -rf www $(APP)-$(VERSION)/www
#	cp -rf INSTALL $(APP)-$(VERSION)/
	tar cvzf $(APP)-$(VERSION).tgz $(APP)-$(VERSION)
	rm -rf $(APP)-$(VERSION)

clean:
	rm *.s -rf
	rm *.o -rf
	rm *.obj -rf
	rm *.oo -rf
	rm *~ -rf
	rm -rf .depend
	rm -rf *.so
	rm -rf *.so.*
	rm -rf $(APP)
	rm -rf gmon.out
	rm -rf config.h
	rm -rf Makefile.rules

cleanall: clean

source: cleanall

-include $(DEPENDFILE)
