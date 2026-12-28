/*==============================================================================
@file   siminit.c

@author Daniel Zorychta

@brief  Initialization daemon of the POSIX simulator.

        MIT License

        Copyright (C) 2026 Daniel Zorychta <daniel.zorychta@gmail.com>

        Permission is hereby granted, free of charge, to any person obtaining
        a copy of this software and associated documentation files (the
        "Software"), to deal in the Software without restriction, including
        without limitation the rights to use, copy, modify, merge, publish,
        distribute, sublicense, and/or sell copies of the Software, and to
        permit persons to whom the Software is furnished to do so, subject to
        the following conditions:

        The above copyright notice and this permission notice shall be included
        in all copies or substantial portions of the Software.

        THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
        OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
        FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
        THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR
        OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
        ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
        OTHER DEALINGS IN THE SOFTWARE.

==============================================================================*/

/*==============================================================================
  Include files
==============================================================================*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <dnx/misc.h>
#include <dnx/os.h>
#include <dnx/thread.h>
#include <dnx/net.h>
#include <dnx/vt100.h>
#include <unistd.h>

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#if __LIBC_PERMISSIONS_ENABLE__ == _YES_
/*
 * Example user of the second terminal (F2): shell without root privileges, the
 * first terminal (F1) is the shell of root. Login with password: start
 * "login -l" as root instead (accounts in /etc/passwd and /etc/shadow, see
 * auth library, tools/mkpasswd.py).
 */
#define USER_UID  1000
#define USER_GID  1000
#define USER_HOME "/home/user"
#endif

/* host disk with ROMFS image (simulator option: --disk 0=<file>:ro) */
#define ROMFS_HOST_DISK 0

/* number of simulated UARTs (/dev/ttyS0..15, kernel _HOST_UART_COUNT) */
#define SIM_UART_COUNT 16

/* host disks connected by the simulator --disk option (1 -> sda, 2 -> sdb, ...) */
#define FIRST_DATA_HOST_DISK 1
#define LAST_DATA_HOST_DISK  3

/* network configuration file (ROMFS) */
#define NETMGR_CONFIG_FILE "/etc/sim/netmgr.conf"

/* number of primary partitions in MBR */
#define NUMBER_OF_PARTITIONS 15

/* directory of other appsets linked with the simulator (SIM_APPSETS): /opt/<appset name> */
#define APPSETS_DIR "/opt"

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
/*
 * Reference of other appset linked with the simulator (SIM_APPSETS), generated
 * by tools/appset/addapps.sh in the section dnx_appset_tables.
 */
typedef struct {
        const void *table;
        uint32_t size;
        const char *name;
} appset_ref_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/
static void mount_appsets(void);
static bool start_service_manager(void);

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        char str[100];
        char disk_path[20];
        char part_path[20];
        char mnt_path[24];
};

static const char *const FILE_SYSTEMS[] = {"fatfs", "ext4fs"};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(siminit, STACK_SIZE_1K);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief Function initializes basic file system.
 */
//==============================================================================
static void create_base_file_system_structure(void)
{
        mount("ramfs", "", "/", "");

        mkdir("/dev", 0777);
        mkdir("/tmp", 0777);
        mkdir("/run", 0777);
        mkdir("/mnt", 0777);
        mkdir("/proc", 0777);
        mkdir("/etc", 0777);
        chmod("/tmp", 0777); // writable for all users
        chmod("/run", 0777);

#if __LIBC_PERMISSIONS_ENABLE__ == _YES_
        mkdir("/home", 0755);   // home folders of users
        mkdir(USER_HOME, 0700); // home folder of example user (F2 terminal)
        chown(USER_HOME, USER_UID, USER_GID);
#endif

        mount("procfs", "", "/proc", "");

        /* programs of the main appset as files */
        mkdir("/bin", 0777);
        if (mount("appsetfs", "", "/bin", "") != 0) {
                remove("/bin");
        }
}

//==============================================================================
/**
 * @brief Function initialize basic drivers. The UART0 is connected to the
 *        host terminal.
 */
//==============================================================================
static void initialize_basic_drivers(void)
{
        driver_init("RTC", 0, 0, "/dev/rtc", NULL);

        driver_init("GPIO", 0, 0, "/dev/gpio", NULL);

        driver_init("UART", 0, 0, "/dev/ttyS0", NULL);

        driver_init("TTY", 0, 0, "/dev/tty0", "input_file=/dev/ttyS0,output_file=/dev/ttyS0");
}

//==============================================================================
/**
 * @brief Function open output stream.
 */
//==============================================================================
static void open_output_stream(void)
{
        stdout = fopen("/dev/tty0", "r+");
        stderr = stdout;
}

//==============================================================================
/**
 * @brief Function initialize additional drivers.
 */
//==============================================================================
static void initialize_additional_drivers(void)
{
        /* UARTs connected by the simulator --uart option or by board models (not
         * connected UART drops data) */
        for (int major = 1; major < SIM_UART_COUNT; major++) {
                char path[16];
                snprintf(path, sizeof(path), "/dev/ttyS%d", major);
                driver_init("UART", major, 0, path, NULL);
        }

        driver_init("TTY", 0, 1, "/dev/tty1", NULL);
        driver_init("TTY", 0, 2, "/dev/tty2", NULL);
        driver_init("TTY", 0, 3, "/dev/tty3", NULL);

        driver_init("ZERO", 0, 0, "/dev/zero", NULL);
        driver_init("ZERO", 1, 0, "/dev/null", NULL);
        driver_init("URANDOM", 0, 0, "/dev/urandom", NULL);
        driver_init("CRYPTO", 0, 0, "/dev/crypto", NULL);
        chmod("/dev/zero", 0666); // device files of all users (others: only root)
        chmod("/dev/null", 0666);
        chmod("/dev/urandom", 0444);
        chmod("/dev/crypto", 0666);
}

//==============================================================================
/**
 * @brief Function try to mount device by using all known file systems.
 *
 * @param dev           device path
 * @param mnt           mount point path
 *
 * @return On success true is returned, otherwise false.
 */
//==============================================================================
static bool mount_device(const char *dev, const char *mnt)
{
        struct stat info;
        if ((stat(dev, &info) != 0) || (info.st_size == 0)) {
                return false;
        }

        mkdir(mnt, 0777);

        for (size_t i = 0; i < ARRAY_SIZE(FILE_SYSTEMS); i++) {
                if (mount(FILE_SYSTEMS[i], dev, mnt, "") == 0) {
                        return true;
                }
        }

        remove(mnt);

        return false;
}

//==============================================================================
/**
 * @brief Function initialize data disk connected by the simulator --disk
 *        option (raw device /dev/hostdiskN). Disk /dev/sdX and its partitions
 *        are created according to the partition table (GPT or MBR): /dev/sdX1..,
 *        named GPT partitions /dev/sdX-<name>. Partitions are mounted in the
 *        /mnt/sdX1.. folders. Disk without partition table has
 *        partition 1 on the entire disk. If no partition can be mounted then
 *        entire disk is mounted in the /mnt/sdX folder.
 *
 * @param disk          host disk number
 */
//==============================================================================
static void mount_data_disk(u8_t disk)
{
        char letter = 'a' + (disk - FIRST_DATA_HOST_DISK);

        snprintf(global->part_path, sizeof(global->part_path), "/dev/hostdisk%u", disk);
        snprintf(global->disk_path, sizeof(global->disk_path), "/dev/sd%c", letter);

        snprintf(global->str, sizeof(global->str), "path=%s,nodes=%s", global->part_path, global->disk_path);

        if ((driver_init("HOSTDISK", disk, 0, global->part_path, NULL) != 0) ||
                (driver_init("PART", disk, 0, global->disk_path, global->str) != 0)) {
                return;
        }

        bool mounted = false;

        for (u8_t i = 1; i <= NUMBER_OF_PARTITIONS; i++) {
                snprintf(global->part_path, sizeof(global->part_path), "%s%u", global->disk_path, i);
                snprintf(global->mnt_path, sizeof(global->mnt_path), "/mnt/sd%c%u", letter, i);
                mounted |= mount_device(global->part_path, global->mnt_path);
        }

        if (!mounted) {
                snprintf(global->mnt_path, sizeof(global->mnt_path), "/mnt/sd%c", letter);
                mount_device(global->disk_path, global->mnt_path);
        }
}

//==============================================================================
/**
 * @brief Mount file systems. ROMFS image is connected by the simulator
 *        --disk 0=<file>:ro option and it is mounted in the /etc folder. Host directory selected
 *        "host" (--hostfs host=<dir>) is mounted in the /host folder. Disks selected
 *        by the --disk 1..3 options are mounted in the /mnt folder.
 */
//==============================================================================
static void mount_file_systems(void)
{
        if (driver_init("HOSTDISK", ROMFS_HOST_DISK, 0, "/dev/rom", NULL) == 0) {
                if (mount("romfs", "/dev/rom", "/etc", "validate") != 0) {
                        perror("romfs");
                }
        }

        /* host directory selected by the --hostfs host=<dir> option */
        mkdir("/host", 0777);
        if (mount("hostfs", "host://host", "/host", "") != 0) {
                remove("/host");
        }

        /* disks selected by the --disk option */
        for (u8_t disk = FIRST_DATA_HOST_DISK; disk <= LAST_DATA_HOST_DISK; disk++) {
                mount_data_disk(disk);
        }

        mount_appsets();
}

//==============================================================================
/**
 * @brief Function mounts other appsets linked with the simulator (SIM_APPSETS)
 *        in /opt/<appset name>: memblock device of the program table
 *        (/dev/appset<n>) and appsetfs, as an appset partition of the
 *        microcontroller. Programs are started by path or found in the program
 *        search path of the kernel configuration.
 */
//==============================================================================
static void mount_appsets(void)
{
        extern const appset_ref_t __start_dnx_appset_tables[] __attribute__((weak));
        extern const appset_ref_t __stop_dnx_appset_tables[] __attribute__((weak));

        u8_t n = 0;

        for (const appset_ref_t *ref = __start_dnx_appset_tables; ref && (ref < __stop_dnx_appset_tables);
                ref++, n++) {

                snprintf(global->disk_path, sizeof(global->disk_path), "/dev/appset%u", n);
                snprintf(global->str, sizeof(global->str), "memory_address=%#lx,block_size=%lu,access=rdonly",
                        (unsigned long)(uintptr_t)ref->table, (unsigned long)ref->size);

                if (driver_init("MEMBLOCK", n, 0, global->disk_path, global->str) != 0) {
                        printf("Appset %s not mounted: %s\n", ref->name, strerror(errno));
                        continue;
                }

                snprintf(global->str, sizeof(global->str), APPSETS_DIR "/%s", ref->name);

                mkdir(APPSETS_DIR, 0777);
                mkdir(global->str, 0777);

                if (mount("appsetfs", global->disk_path, global->str, "") != 0) {
                        printf("Appset %s not mounted: %s\n", ref->name, strerror(errno));
                        remove(global->str);
                }
        }
}

//==============================================================================
/**
 * @brief Show kernel panic message.
 */
//==============================================================================
static void show_kernel_panic_message(void)
{
        kernel_panic_info_t info;
        if (get_kernel_panic_info(&info)) {
                printf(VT100_FONT_COLOR_RED);
                printf("*** %s ***\n",
                        info.flags & KERNEL_PANIC_FLAG__KERNEL_PANIC ? "KERNEL PANIC" : "APP CRASH");
                printf("  Cause  : %s (%d)\n", info.cause_str, info.cause);
                printf("  PID    : %u (%.*s)\n", info.pid, sizeof(info.name), info.name);
                printf("  TID    : %u\n", info.tid);
                printf("  SYSCALL: %u\n", info.syscall);
                printf(VT100_RESET_ATTRIBUTES "\n");
        }
}

//==============================================================================
/**
 * @brief Function print system log messages.
 */
//==============================================================================
static void print_system_log_messages(void)
{
        struct timeval t = {0, 0};

        while (syslog_read(global->str, sizeof(global->str), &t, &t)) {
                printf("[%lld.%06lu] %s\n", t.tv_sec, t.tv_usec, global->str);
        }
}

//==============================================================================
/**
 * @brief Function initialize network.
 */
//==============================================================================
static void initialize_network(void)
{
        ifadd("unix", NET_FAMILY__UNIX, NULL);
        ifup("unix", NULL, 0);

        /*
         * Ethernet interface is available when simulator is started with
         * --tap <name> option or the board script attached Ethernet models
         * (eth.attach()). Interface is configured by the netmgr program.
         *
         * Driver HOSTNET (sockets of the host) is in the kernel when TCP/IP
         * stack based on hardware sockets is selected instead of lwIP. Services
         * are available on ports of the host increased by 10000 (e.g. telnet
         * 10023), so root privileges are not needed.
         */
        if ((driver_init("HOSTNET", 0, 0, "/dev/eth", "port_offset=10000") == 0) or
                (driver_init("ETH", 0, 0, "/dev/eth", NULL) == 0)) {
                static const process_attr_t attr = {
                        .cwd = "/",
                        .fd_stderr = -1,
                        .fd_stdin = -1,
                        .fd_stdout = -1,
                        .detached = true,
                        .p_stderr = "/dev/tty0",
                        .p_stdin = "/dev/null",
                        .p_stdout = "/dev/tty0",
                        .priority = PRIORITY_NORMAL,
                };

                process_create("netmgr --daemon " NETMGR_CONFIG_FILE, &attr);
        }
}

//==============================================================================
/**
 * @brief Function start shell on selected terminal.
 *
 * @param tty           terminal path
 */
//==============================================================================
static void start_shell(const char *tty)
{
        process_attr_t attr = {
                .cwd = "/",
                .fd_stderr = -1,
                .fd_stdin = -1,
                .fd_stdout = -1,
                .detached = true,
                .p_stderr = tty,
                .p_stdin = tty,
                .p_stdout = tty,
                .priority = PRIORITY_NORMAL,
        };

#if __LIBC_PERMISSIONS_ENABLE__ == _YES_
        if (isstreq(tty, "/dev/tty1")) {
                attr.cwd = USER_HOME;
                process_create_as("dsh", &attr, USER_UID, USER_GID);

        } else {
#else
        }
#endif
                process_create("dsh", &attr);
        }
}

//==============================================================================
/**
 * @brief Function start user programs.
 */
//==============================================================================
static void start_user_programs(void)
{
        start_shell("/dev/tty0");
        start_shell("/dev/tty1");
        start_shell("/dev/tty2");
        start_shell("/dev/tty3");
}

//==============================================================================
/**
 * @brief Function starts service manager instead of other programs when host
 *        directory contains unit files (--hostfs host=<dir>, directory <dir>/initsys).
 */
//==============================================================================
static bool start_service_manager(void)
{
        struct stat info;
        if ((stat("/host/initsys", &info) != 0) || !S_ISDIR(info.st_mode)) {
                return false;
        }

        static const process_attr_t attr = {
                .cwd = "/",
                .fd_stderr = -1,
                .fd_stdin = -1,
                .fd_stdout = -1,
                .detached = true,
                .p_stderr = "/dev/tty0",
                .p_stdin = "/dev/tty0",
                .p_stdout = "/dev/tty0",
                .priority = PRIORITY_NORMAL,
        };

        return process_create("initsys -d /host/initsys", &attr) != 0;
}

//==============================================================================
/**
 * @brief Program main function
 *
 * @param  argc         count of arguments
 * @param *argv[]       argument table
 *
 * @return program status
 */
//==============================================================================
int main(int argc, char *argv[])
{
        UNUSED_ARG2(argc, argv);

        create_base_file_system_structure();
        initialize_basic_drivers();
        open_output_stream();
        initialize_additional_drivers();
        mount_file_systems();
        show_kernel_panic_message();
        print_system_log_messages();

        if (!start_service_manager()) {
                initialize_network();
                start_user_programs();
        }

        return EXIT_SUCCESS;
}

/*==============================================================================
  End of file
==============================================================================*/
