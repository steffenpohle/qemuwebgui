# QEmuWebGui

QEmuWebGui is an experimental web-based management application for QEMU virtual
machines. It provides a browser interface for creating and controlling VMs,
configuring virtual networks and disks, managing ISO images, and administering
application users.

The application currently targets Linux on x86-64 systems and uses systemd as
the recommended service manager.

## Features

Required libraries:

- `libsll-dev`
- `libarchive`
- [`libUDPTCPNetwork`](https://www.gulpe.de/gitea/steffen/libUDPTCPNetwork)

- Create, edit, start, and stop QEMU virtual machines.
- Clone virtual machines with independent copies of their virtual disks and an
  option to retain the source MAC addresses.
- VM target architectures are discovered from executable `qemu-system-*`
  binaries installed in `/usr/bin`.
- Select a machine type for each architecture from QEMU's available options,
  with the default machine listed first and descriptions shown.
- Configure CPU cores, memory, KVM acceleration, and display options.
- VNC displays for local or remote access, with optional password protection.
- Open an interactive browser VNC viewer for running VMs.
- Automatic VM start at application startup.
- Automatic VM restart after a process failure, up to five attempts.
- Disk images attached to virtual machines, including disk creation and resizing.
- Advanced per-drive QEMU backend, device, and controller options.
- ISO image discovery from a configured ISO directory.
- QEMU network interfaces using TAP, VDE, user networking, or custom arguments.
- Create and manage VDE switches and optional plugs.
- SSH tunnels and VDE-to-TAP plugs for VDE networking.
- User authentication, session management, and an initial `admin` setup workflow.
- HTTP and HTTPS web listeners.
- Settings and application status shown in the browser.


## Screenshots

![QEMU01](./screenshots/QEmuWebGui-QEMU01.png)
![Switch01](./screenshots/QEmuWebGui-Switch01.png)
![VNC01](./screenshots/QEmuWebGui-VNC01.png)

## SSH tunnel setup

SSH tunnel plugs use the app's public key for login and verify the remote
server's host key separately. Add the app's public key to the remote account's
`authorized_keys`, then open **Settings → Trusted SSH server host keys** and
add the remote host, SSH port, and its public host key (for example, the line
from `/etc/ssh/ssh_host_ed25519_key.pub`); Settings can also fetch the public
key from the host. A fetched key is not trusted automatically. Verify its
value against a copy from a trusted channel before adding it. The host and
port must match the SSH tunnel plug's configuration. Host verification remains
enabled; trusted keys are stored in the app's data directory under
`ssh/known_hosts`.

## Requirements

Build the application with:

- A C++11-capable compiler, such as `g++`
- GNU Make
- POSIX threads
- `objcopy`
- `tar`
- The libvncclient and libpng development libraries, with `pkg-config`
- `libsdl-dev`
- The [`UDPTCPNetwork` development headers and library](https://www.gulpe.de/gitea/steffen/libUDPTCPNetwork)
- The libarchive development library

Runtime requirements include:

- QEMU system emulator binaries in `/usr/bin` for the VM architectures you use
- `qemu-img` for creating and resizing disk images
- Optional VDE support: `vdeswitch`, `vde_plug`, and `vde_plug2tap`
- Optional SSH/VDE tunnel support: `ssh`, `ssh-keygen`, `ssh-keyscan`, `dpipe`, and `vde_plug`
- OpenSSL if you want to generate a self-signed HTTPS certificate
- systemd if you use the supplied service unit

The default paths and ports are configured in `Makefile`:

| Setting | Default |
| --- | --- |
| Installation directory | `/usr/local/bin` |
| Systemd unit directory | `/usr/local/lib/systemd/system` |
| Configuration directory | `/etc/QEmuWebGui` |
| Application data | `/var/lib/QEmuWebGui` |
| Runtime directory | `/run/QEmuWebGui` |
| Disk images | `/VM/Disk` |
| ISO images | `/VM/ISO` |
| HTTP port | `8084` |
| HTTPS port | `8085` |
| QEMU executable | `/usr/bin/qemu-system-x86_64` |
| VDE switch executable | `/usr/bin/vdeswitch` |

The disk directory must be writable by the application service account. The ISO
directory must be readable. The application does not start when these
directories are missing or do not have the required permissions.

Each drive has a **Connection / driver** selector for IDE/ATA, SATA, SCSI, USB,
or VirtIO (disks only). The image selector remains available for both disk
images and CD-ROM ISO images. The disk image format defaults from its filename
extension and can be overridden in the **Image format** selector. Choose
**Custom (advanced settings)** to enter QEMU's `-drive` interface, ID, extra
options, and optional controller/device manually. For example, set the
interface to `none`, drive ID to `hd0`, controller device to
`virtio-scsi-pci,id=scsi0`, device model to `scsi-hd`, and device options to
`drive=hd0,bus=scsi0.0` to produce the matching QEMU controller, drive, and
device arguments. Enter QEMU properties only, without `-drive` or `-device`
prefixes.

## Building

Generate the compiled configuration and build the binary:

```sh
make config
make
```

To clean and rebuild from source:

```sh
make clean
make config
make
```

To override a default setting, pass it to Make before generating `config.h`.
For example:

```sh
make config \
  PREFIX=/usr \
  HTTP_PORT=8084 \
  HTTPS_PORT=8085 \
  VMDISK_PATH=/srv/qemu/disks \
  VMISO_PATH=/srv/qemu/iso
make
```

You can run the binary directly for testing, but it requires writable access to
the VM disk directory and readable access to the VM ISO directory:

```sh
sudo mkdir -p /VM/Disk /VM/ISO
./QEmuWebGui
```

## Installation

### 1. Prepare the required directories

```sh
sudo mkdir -p /VM/Disk /VM/ISO
sudo chown root:root /VM/Disk /VM/ISO
sudo chmod 0755 /VM/Disk /VM/ISO
```

Choose different VM directories if needed and set them with `VMDISK_PATH` and
`VMISO_PATH` when running `make config`.

### 2. Build and install

```sh
make config
make
sudo make install
```

The install target:

- Creates `/usr/local/bin/QEmuWebGui`
- Creates `/etc/QEmuWebGui`
- Creates `/var/lib/QEmuWebGui`
- Creates `/run/QEmuWebGui`
- Creates the `qemuwebgui-service` system account
- Installs `QEmuWebGui.service`
- Reloads systemd when it is available

The service will be installed but not started automatically. Enable it with:

```sh
sudo systemctl enable --now QEmuWebGui.service
```

Check its status and logs with:

```sh
sudo systemctl status QEmuWebGui.service
sudo journalctl -u QEmuWebGui.service
```

### 3. Configure HTTPS

The web server expects `ssl.key` and `ssl.crt` in the service working
directory, `/var/lib/QEmuWebGui`.

Generate a self-signed certificate for testing:

```sh
make keygen
sudo install -m 0600 ssl.key /var/lib/QEmuWebGui/ssl.key
sudo install -m 0644 ssl.crt /var/lib/QEmuWebGui/ssl.crt
sudo chown qemuwebgui-service:qemuwebgui-service \
  /var/lib/QEmuWebGui/ssl.key \
  /var/lib/QEmuWebGui/ssl.crt
sudo systemctl restart QEmuWebGui.service
```

For production, replace the generated files with a certificate and private key
issued for the host name by an appropriate certificate authority.

## First Use

On the first request, QEmuWebGui redirects to the initial setup page. Create a
password for the initial `admin` account. The username is `admin`.

Open:

- `http://localhost:8084`
- `https://localhost:8085`

For remote access, replace `localhost` with the server address and ensure the
selected ports are allowed by the host firewall.

User information is stored in `/var/lib/QEmuWebGui/users.json`. VM and VDE
configurations are also stored beneath the application data directory.

## Disk and Network Paths

Disk images and ISO files are discovered only from the configured directories.
Create new disk images from the VM editor or the disk page.

The disk page can increase a disk image's virtual capacity. QEMU disk images
must not be resized while an attached VM is running.

VDE switches use sockets beneath `/var/lib/QEmuWebGui/vdeswitch`. Switches and
VDE plugs can be configured through the web interface and set to start
automatically with QEmuWebGui.

Network Connectivity

For simple testing, the user network works fine with QEMU. If a real network is needed, a TAP interface or a vde_switch with a connected vde_plug2tap is recommended. Tunneled connections via SSH using dpipe and vde_plug also work.

Setting up a TAP interface and bridge

Since my basement home server has a manual network configuration, I chose to place the configuration in the /etc/network/interfaces file:


```sh
# The loopback network interface
auto lo br0
iface lo inet loopback

# The primary network interface
iface enp3s0 inet manual
iface br0 inet static
    bridge_ports enp3s0
    address 192.168.0.1
    broadcast 192.168.0.255
    netmask 255.255.255.0
    gateway 192.168.0.254

iface br0 inet6 auto 

auto tapVM
iface tapVM inet manual
    pre-up ip tuntap add dev $IFACE mode tap user qemuwebgui-service
    pre-up ip link set $IFACE up
    pre-up ip link set $IFACE master br0
    post-down ip link set $IFACE nomaster
    post-down ip link set $IFACE down
    post-down ip tuntap del dev $IFACE mode tap 
```

With this setup, any ```vde_plug2tap``` and QEMU network interface should be able to connect.

## Security Notes

- Protect both web ports with a firewall if the server is reachable remotely.
- Use HTTPS with a valid certificate for remote administration.
- Password-protect remotely accessible VNC displays.
- Check that the service account has only the VM disk, ISO, QEMU, and network
  permissions it needs.
- TAP and VDE configuration may require additional host network privileges,
  depending on your system and QEMU configuration.

## Uninstall

```sh
sudo make uninstall
```

The uninstall target preserves non-empty application directories and
configuration or state files, including `users.json`. Remove those directories
manually only if you no longer need the stored data.
