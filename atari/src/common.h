/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   Types and functions shared by cinetos.c and net.c */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;
typedef short s16;
typedef long s32;

void copy_bytes(u8 *destination, const u8 *source, s32 size);

/* net.c: NetUSBee / EtherNEC. All of them run in supervisor mode */
int net_start(u32 fixed_ip);
void net_stop(void);
int net_open(u32 server, u16 server_port, const char *request);
s32 net_read(u8 *buffer, s32 size);
void net_close(void);
extern u32 net_ip, net_received, net_overflows, net_quiet, net_gaps, net_segments, net_short;
