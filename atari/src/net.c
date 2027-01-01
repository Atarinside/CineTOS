/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   NetUSBee / EtherNEC driver (RTL8019AS chip on the cartridge port), with just enough TCP/IP to download one file:
   ARP, DHCP, one TCP connection, HTTP request. No STinG needed.

   It was written for speed on a slow bus. The data go from the card straight to their final place; the card itself is
   used as a buffer, and acknowledgements are sent at the right moment so that the server never overflows it: the card
   holds only 26 pages of 256 bytes, hence the small window. Two segments received out of order can be kept aside
   (SACK).

   The byte-level access to the card comes from XNETFTP, by Haltero / Abstract (MIT licence, see licenses/XNETFTP-MIT.txt).
 */

#include "common.h"

extern void nic_read_bytes(u8 *, s32), nic_write_bytes(const u8 *, s32);
extern s32 nic_probe(void), data_cache_off(void);
extern void data_cache_back(s32);

enum { TCP_FIN = 1, TCP_SYN = 2, TCP_RST = 4, TCP_PSH = 8, TCP_ACK = 16 };

/* The cartridge port cannot be written: the card takes the value to write from the address bus */
#define RD(r) (*(volatile u8 *)(0xFA0000UL + ((u32)(r) << 9)))
#define WR(r, v) ((void)*(volatile u8 *)(0xFB0000UL + ((u32)(r) << 9) + ((u32)(u8)(v) << 1)))

/* Registers of the DP8390, page 0, as seen when writing */
enum { CR, PSTART, PSTOP, BNRY, TPSR, TBCR0, TBCR1, ISR, RSAR0, RSAR1, RBCR0, RBCR1, RCR, TCR, DCR, IMR, RESET = 31 };

/* Memory of the card, in pages of 256 bytes: one transmit buffer, then the receive ring */
#define TX_PAGE 0x40
#define RX_FIRST 0x46
#define RX_END 0x60
/* Three full segments: what the ring can hold */
#define WINDOW (3 * 1460)
#define HZ_200 (*(volatile u32 *)0x4BAUL)
static u8 next_page, mac[6], peer_mac[6], frame_out[600], saved_card[16];
static u32 ip, net_mask, gateway, peer_ip, neighbour;
static u16 peer_port;
static int card_open, draining;
static u8 rx_filter = 4;
/* 10 seconds without data: the server is gone */
#define SILENCE_MAX 2000
/* Counters, for the information page and for debugging */
u32 net_bad_headers, net_kept, net_received, net_overflows, net_quiet, net_gaps, net_segments, net_short;
u32 net_ip;

/* Network byte order is the one of the 68000; only the alignment matters. */
static u16 get16(const volatile u8 *p) { return p[0] << 8 | p[1]; }

static u32 get32(const volatile u8 *p) { return (u32)get16(p) << 16 | get16(p + 2); }

static void put16(volatile u8 *p, u16 v)
{
  p[0] = v >> 8;
  p[1] = v;
}

static void put32(volatile u8 *p, u32 v)
{
  put16(p, v >> 16);
  put16(p + 2, v);
}

static int same_bytes(const u8 *a, const u8 *b, int n)
{
  while (n--)
    if (*a++ != *b++) return 0;
  return 1;
}

/* In 1/200 s. */
static void wait_ticks(u32 ticks)
{
  u32 start = HZ_200;
  while (HZ_200 - start < ticks);
}

/* Waits for one bit of the interrupt status register. 0 if it never comes. */
static int wait_isr(u8 bits)
{
  u16 patience = 20000;
  while (!(RD(ISR) & bits))
    if (!--patience) return 0;
  return 1;
}

/* Starts a transfer between the memory of the card and the cartridge port. Command: 0x0A read, 0x12 write. */
static void remote_dma(u16 address, u16 length, u8 command)
{
  WR(CR, 0x22);
  WR(ISR, 0x40);
  WR(RBCR0, length);
  WR(RBCR1, length >> 8);
  WR(RSAR0, address);
  WR(RSAR1, address >> 8);
  WR(CR, command);
}

/* Copies "length" bytes from the memory of the card. */
static void card_read(u16 address, u8 *dst, u16 length)
{
  remote_dma(address, length, 0x0A);
  nic_read_bytes(dst, length);
  wait_isr(0x40);
  WR(ISR, 0x40);
}

/* Same as card_read, from the receive ring: goes back to its start when the end is reached. */
static void ring_read(u16 address, u8 *dst, u16 length)
{
  u16 to_end;
  if (address >= RX_END << 8) address -= (RX_END - RX_FIRST) << 8;
  to_end = (RX_END << 8) - address;
  if (to_end >= length)
    card_read(address, dst, length);
  else {
    card_read(address, dst, to_end);
    card_read(RX_FIRST << 8, dst + to_end, length - to_end);
  }
}

/* Programs the card: 16-page transmit buffer, receive ring, our address, then starts it. */
static void card_setup(void)
{
  int i;
  WR(CR, 0x21);
  WR(DCR, 0x48);
  WR(RBCR0, 0);
  WR(RBCR1, 0);
  WR(RCR, 0x20);
  WR(TCR, 2);
  WR(PSTART, RX_FIRST);
  WR(PSTOP, RX_END);
  WR(BNRY, RX_FIRST);
  WR(TPSR, TX_PAGE);
  WR(IMR, 0);
  WR(CR, 0x61);
  for (i = 0; i < 6; i++) WR(1 + i, mac[i]);
  for (i = 0; i < 8; i++) WR(8 + i, 0);
  WR(7, RX_FIRST + 1);
  WR(CR, 0x21);
  WR(ISR, 0x7F);
  WR(CR, 0x22);
  next_page = RX_FIRST + 1;
  draining = 0;
  WR(TCR, 0);
  WR(RCR, rx_filter);
}

/* Settings of the program which used the card before us (uIPtool...), read from register page 2. */
static void card_save(void)
{
  static const u8 page2[7] = {PSTART, PSTOP, TPSR, RCR, TCR, DCR, IMR};
  int i;
  saved_card[15] = 0;
  if ((RD(CR) & 0x3F) != 0x22) return;
  WR(CR, 0xA2);
  for (i = 0; i < 7; i++) saved_card[i] = RD(page2[i]);
  WR(CR, 0x62);
  saved_card[7] = RD(7);
  for (i = 0; i < 6; i++) saved_card[8 + i] = RD(1 + i);
  WR(CR, 0x22);
  saved_card[14] = RD(BNRY);
  saved_card[15] = 1;
}

/* Gives the card back as we found it. */
static void card_restore(void)
{
  int i;
  WR(CR, 0x21);
  wait_ticks(2);
  if (!saved_card[15]) return;
  WR(DCR, saved_card[5] & 0x7F);
  WR(RBCR0, 0);
  WR(RBCR1, 0);
  WR(RCR, 0x20);
  WR(TCR, 2);
  WR(PSTART, saved_card[0]);
  WR(PSTOP, saved_card[1]);
  WR(TPSR, saved_card[2]);
  WR(BNRY, saved_card[14]);
  WR(ISR, 0xFF);
  WR(CR, 0x61);
  for (i = 0; i < 6; i++) WR(1 + i, saved_card[8 + i]);
  WR(7, saved_card[7]);
  WR(CR, 0x22);
  WR(IMR, saved_card[6] & 0x7F);
  WR(TCR, saved_card[4] & 0x1F);
  WR(RCR, saved_card[3] & 0x3F);
}

/* Copies a frame to the card and sends it. */
static int send_frame(const u8 *frame, u16 length)
{
  u16 patience = 20000;
  if (length < 60) length = 60;
  while (RD(CR) & 4)
    if (!--patience) {
      card_setup();
      break;
    }
  remote_dma(TX_PAGE << 8, length, 0x12);
  nic_write_bytes(frame, length);
  if (!wait_isr(0x40)) return 0;
  WR(ISR, 0x40);
  WR(TPSR, TX_PAGE);
  WR(TBCR0, length);
  WR(TBCR1, length >> 8);
  WR(CR, 0x26);
  return 1;
}

/* Internet checksum (RFC 1071). */
static u16 checksum(const u8 *p, u16 length, u32 sum)
{
  for (; length > 1; length -= 2, p += 2) sum += get16(p);
  if (length) sum += *p << 8;
  while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
  return ~sum;
}

/* Ethernet header; no destination means broadcast. */
static void make_ethernet(const u8 *dst, u16 type)
{
  int i;
  for (i = 0; i < 6; i++) {
    frame_out[i] = dst ? dst[i] : 0xFF;
    frame_out[6 + i] = mac[i];
  }
  put16(frame_out + 12, type);
}

/* IP header. "length" counts the bytes after it. */
static void make_ip(const u8 *dst_mac, u32 dst, u8 protocol, u16 length)
{
  static u16 ident;
  u8 *p = frame_out + 14;
  make_ethernet(dst_mac, 0x800);
  p[0] = 0x45;
  p[1] = 0;
  put16(p + 2, 20 + length);
  put16(p + 4, ident++);
  put16(p + 6, 0x4000);
  p[8] = 64;
  p[9] = protocol;
  put16(p + 10, 0);
  put32(p + 12, ip);
  put32(p + 16, dst);
  put16(p + 10, checksum(p, 20, 0));
}

/* ARP request (1) or answer (2). */
static void send_arp(int operation, const u8 *to, u32 target)
{
  u8 *p = frame_out + 14;
  int i;
  make_ethernet(operation == 1 ? 0 : to, 0x806);
  put16(p, 1);
  put16(p + 2, 0x800);
  p[4] = 6;
  p[5] = 4;
  put16(p + 6, operation);
  for (i = 0; i < 6; i++) {
    p[8 + i] = mac[i];
    p[18 + i] = operation == 1 ? 0 : to[i];
  }
  put32(p + 14, ip);
  put32(p + 24, target);
  for (i = 42; i < 60; i++) frame_out[i] = 0;
  send_frame(frame_out, 60);
}

/* Where the program wants its data, and how many bytes. What comes in excess waits in "spare" */
static u8 *user_dest;
static s32 user_wants;
static u8 spare[1460];
static u16 spare_count, spare_index;
static u32 tcp_seq, tcp_ack;
static u16 local_port;
/* 0 closed, 1 opening, 2 open, 3 closed by the server, 4 error */
static int tcp_state, ack_now;

static u32 acked, last_frame_time;
static int ack_pending;
static int gap_seen;
static u16 largest_segment;

/* Time in steps of 26 microseconds: the 200 Hz counter plus the current value of Timer C. */
static u32 timer_26us(void)
{
  u32 ticks;
  u8 count;
  do {
    ticks = HZ_200;
    count = *(volatile u8 *)0xFFFFFA23UL;
  } while (ticks != HZ_200);
  return ticks * 192 + 192 - count;
}

/* No frame for 4 ms (in steps of 26 us): the burst of the server is over */
#define QUIET 154

/* Segments received before the previous one. "done": bytes already delivered; "ready": no gap before it any more */
static struct {
  u32 seq;
  u16 length, done;
  u8 ready;
  u8 data[1460];
} early[2];

static u32 highest_seen, window_edge;
static int sack_ok;

/* Data kept aside and now in the right order: to their final place. */
static void deliver_early(void)
{
  while (user_wants) {
    int i, first = -1;
    u16 size;
    for (i = 0; i < 2; i++)
      if (early[i].length && early[i].ready && (first < 0 || (s32)(early[first].seq - early[i].seq) > 0)) first = i;
    if (first < 0) return;
    size = early[first].length - early[first].done;
    if ((s32)size > user_wants) size = user_wants;
    copy_bytes(user_dest, early[first].data + early[first].done, size);
    user_dest += size;
    user_wants -= size;
    early[first].done += size;
    if (early[first].done == early[first].length) early[first].length = 0;
  }
}

/* The gap is filled: the segments kept aside now count. */
static void join_early(void)
{
  int i, again;
  do {
    again = 0;
    for (i = 0; i < 2; i++)
      if (early[i].length && !early[i].ready && (s32)(tcp_ack - early[i].seq) >= 0) {
        s32 already = tcp_ack - early[i].seq;
        if (already >= early[i].length) {
          early[i].length = 0;
          continue;
        }
        early[i].done = already;
        early[i].ready = 1;
        tcp_ack = early[i].seq + early[i].length;
        net_received += early[i].length - already;
        again = 1;
      }
  } while (again);
}

/* ARP: is the address of the server, or of the gateway, known? */
static int neighbour_known;
static u8 *dhcp_buffer;
static u16 dhcp_length;

/* Sends a TCP segment: acknowledgement, request, opening or closing. Announces the segments kept aside (SACK). */
static void send_tcp(u8 flags, const u8 *data, u16 length)
{
  /* the card overflowed: first read what it still holds */
  if (draining && tcp_state == 2 && flags == TCP_ACK) {
    ack_pending = 1;
    return;
  }
  acked = tcp_ack;
  ack_pending = 0;
  last_frame_time = timer_26us();
  u8 *p = frame_out + 34;
  u16 header = 20, i;
  u32 sum, from[2], until[2];
  int blocks = 0;
  if (flags & TCP_SYN)
    header = 28;
  else if (sack_ok) {
    for (i = 0; i < 2; i++)
      if (early[i].length && !early[i].ready) {
        from[blocks] = early[i].seq;
        until[blocks++] = early[i].seq + early[i].length;
      }
    if (blocks == 2) {
      if (until[0] == from[1]) {
        until[0] = until[1];
        blocks = 1;
      } else if (until[1] == from[0]) {
        from[0] = from[1];
        blocks = 1;
      }
    }
    if (blocks) header = 24 + 8 * blocks;
  }
  put16(p, local_port);
  put16(p + 2, peer_port);
  put32(p + 4, tcp_seq);
  put32(p + 8, tcp_ack);
  p[12] = header << 2;
  p[13] = flags;
  /* while a segment is missing, no new data: they would collide with our acknowledgement */
  window_edge = tcp_ack + (blocks ? highest_seen - tcp_ack : WINDOW);
  put16(p + 14, window_edge - tcp_ack);
  put32(p + 16, 0);
  if (flags & TCP_SYN) {
    /* options of the opening: segments of 1460 bytes, SACK allowed */
    put32(p + 20, 0x020405B4UL);
    put32(p + 24, 0x01010402UL);
  } else if (blocks) {
    put32(p + 20, 0x01010500UL | (2 + 8 * blocks));
    for (i = 0; i < blocks; i++) {
      put32(p + 24 + 8 * i, from[i]);
      put32(p + 28 + 8 * i, until[i]);
    }
  }
  for (i = 0; i < length; i++) p[header + i] = data[i];
  make_ip(peer_mac, peer_ip, 6, header + length);
  sum = (ip >> 16) + (ip & 0xFFFF) + (peer_ip >> 16) + (peer_ip & 0xFFFF) + 6 + header + length;
  put16(p + 16, checksum(p, header + length, sum));
  send_frame(frame_out, 34 + header + length);
}

/* Handles one frame of the card, if there is one: ARP, DHCP answer, or TCP segment. Returns 1 if a frame was read.
   The data go from the card to their final place without an intermediate copy. */
static int receive_frame(void)
{
  u8 head[64];
  u16 length, address, k;
  u8 current;
  /* overflow: stop the card, read what the ring holds, then start it again (procedure of the data sheet) */
  if (RD(ISR) & 0x10) {
    net_overflows++;
    WR(CR, 0x21);
    wait_ticks(1);
    WR(RBCR0, 0);
    WR(RBCR1, 0);
    WR(TCR, 2);
    WR(CR, 0x22);
    WR(ISR, 0x10);
    draining = 1;
  }
  WR(CR, 0x62);
  current = RD(7);
  WR(CR, 0x22);
  if (current == next_page && draining) {
    draining = 0;
    WR(TCR, 0);
    if (tcp_state == 2) send_tcp(TCP_ACK, 0, 0);
    return 0;
  }
  if (current == next_page) {
    /* silence: the burst is over, acknowledge now */
    if (ack_pending && tcp_state == 2 && timer_26us() - last_frame_time > QUIET) {
      net_quiet++;
      if (gap_seen && !sack_ok) {
        send_tcp(TCP_ACK, 0, 0);
        send_tcp(TCP_ACK, 0, 0);
        send_tcp(TCP_ACK, 0, 0);
      }
      gap_seen = 0;
      send_tcp(TCP_ACK, 0, 0);
    }
    return 0;
  }
  last_frame_time = timer_26us();

  address = next_page << 8;
  ring_read(address, head, 58);
  length = (head[2] | head[3] << 8) - 4;

  /* impossible header: the ring is corrupted, start again */
  if (!(head[0] & 1) || head[1] < RX_FIRST || head[1] >= RX_END || length < 60 || length > 1518) {
    net_bad_headers++;
    card_setup();
    if (tcp_state == 2) send_tcp(TCP_ACK, 0, 0);
    return 0;
  }
  if (head[16] == 8 && head[17] == 0 && head[18] == 0x45 && !(get16(head + 24) & 0x3FFF)) {
    u16 ip_length = get16(head + 20);
    if (head[27] == 6 && tcp_state && get32(head + 30) == peer_ip && get32(head + 34) == ip &&
        get16(head + 38) == peer_port && get16(head + 40) == local_port) {
      u32 seq = get32(head + 42), their_ack = get32(head + 46);
      u16 header = (head[50] >> 4) * 4, size = ip_length - 20 - header;
      u8 flags = head[51];

      if (flags & TCP_RST) {
        tcp_state = tcp_state == 2 && !user_wants ? 3 : 4;
        /* answer to our opening */
      } else if (tcp_state == 1) {
        if ((flags & (TCP_ACK | TCP_SYN)) == (TCP_ACK | TCP_SYN) && their_ack == tcp_seq + 1) {
          tcp_seq++;
          highest_seen = tcp_ack = seq + 1;
          tcp_state = 2;
          ack_now = 1;
          {
            u8 options[20];
            int j, option_bytes = header - 20;
            if (option_bytes > 20) option_bytes = 20;
            if (option_bytes > 0) {
              ring_read(address + 58, options, (option_bytes + 1) & ~1);
              for (j = 0; j < option_bytes && options[j];) {
                if (options[j] == 1) {
                  j++;
                  continue;
                }
                if (options[j] == 4) sack_ok = 1;
                if (j + 1 >= option_bytes || options[j + 1] < 2) break;
                j += options[j + 1];
              }
            }
          }
        }
      } else if (tcp_state == 2) {

        if (size) {
          net_segments++;
          if (size < 1460) net_short++;
          if ((s32)(tcp_ack - seq) < 0) {
            net_gaps++;
          }
        }
        /* start already received, when the server sends it again */
        s32 overlap = tcp_ack - seq;
        if (size && overlap >= 0 && overlap < size) {
          u16 offset = 18 + 20 + header + overlap;
          size -= overlap;
          tcp_ack += size;
          net_received += size;
          if (size > largest_segment) largest_segment = size;
          join_early();
          if ((s32)(tcp_ack - highest_seen) > 0) highest_seen = tcp_ack;
          /* burst complete: acknowledge before reading, the card keeps the data meanwhile */
          if (!(flags & TCP_FIN)) {
            if ((s32)(tcp_ack + largest_segment - window_edge) > 0)
              send_tcp(TCP_ACK, 0, 0);
            else
              ack_pending = 1;
          }
          k = user_wants > size ? size : user_wants;
          if (k) {
            ring_read(address + offset, user_dest, k);
            user_dest += k;
            user_wants -= k;
          }
          if (k < size) {
            spare_count = size - k;
            spare_index = 0;
            ring_read(address + offset + k, spare, spare_count);
          } else
            deliver_early();
          if (flags & TCP_FIN) {
            tcp_ack++;
            tcp_state = 3;
            send_tcp(TCP_ACK | TCP_FIN, 0, 0);
          }
        } else if (flags & TCP_FIN && !overlap && !size) {
          tcp_ack++;
          tcp_state = 3;
          send_tcp(TCP_ACK | TCP_FIN, 0, 0);
        } else if (size && overlap >= 0)
          ack_pending = 1;
        else if (size) {
          int i, j = -1;
          for (i = 0; i < 2; i++) {
            if (!early[i].length)
              j = i;
            else if (early[i].seq == seq) {
              j = -1;
              break;
            }
          }
          if (j >= 0 && size <= 1460 && seq - tcp_ack < WINDOW) {
            early[j].seq = seq;
            early[j].length = size;
            early[j].done = 0;
            early[j].ready = 0;
            net_kept++;
            ring_read(address + 38 + header, early[j].data, size);
          }
          if ((s32)(seq + size - highest_seen) > 0) highest_seen = seq + size;
          gap_seen = 1;
          if (sack_ok && (s32)(highest_seen + largest_segment - window_edge) > 0) {
            gap_seen = 0;
            send_tcp(TCP_ACK, 0, 0);
          } else
            ack_pending = 1;
        }
      }
    } else if (head[27] == 17 && get16(head + 40) == 68 && dhcp_buffer) {
      dhcp_length = ip_length > 28 ? ip_length - 28 : 0;
      if (dhcp_length > 548) dhcp_length = 548;
      ring_read(address + 46, dhcp_buffer, dhcp_length);
    }
  } else if (head[16] == 8 && head[17] == 6 && length >= 42 && ip) {
    if (get32(head + 32) == neighbour && !neighbour_known) {
      for (k = 0; k < 6; k++) peer_mac[k] = head[26 + k];
      neighbour_known = 1;
    }
    if (get16(head + 24) == 1 && get32(head + 42) == ip) send_arp(2, head + 26, get32(head + 32));
  }
  next_page = head[1];
  /* give the pages back to the card */
  WR(BNRY, next_page == RX_FIRST ? RX_END - 1 : next_page - 1);
  if (ack_now) {
    ack_now = 0;
    send_tcp(TCP_ACK, 0, 0);
  }
  return 1;
}

static u8 dhcp_reply[548];

/* Asks for an address. 1 if we got one. */
static int dhcp(void)
{
  int attempt, type = 1;
  u32 xid = HZ_200 * 1103515245UL + 12345, offer = 0, dhcp_server = 0;
  dhcp_buffer = dhcp_reply;
  for (attempt = 0; attempt < 6; attempt++) {
    u8 *msg = frame_out + 42, *opt;
    int i;
    u32 start;
    for (i = 0; i < 300; i++) msg[i] = 0;
    msg[0] = 1;
    msg[1] = 1;
    msg[2] = 6;
    put32(msg + 4, xid);
    msg[10] = 0x80;
    for (i = 0; i < 6; i++) msg[28 + i] = mac[i];
    put32(msg + 236, 0x63825363UL);
    opt = msg + 240;
    *opt++ = 53;
    *opt++ = 1;
    *opt++ = type;
    *opt++ = 12;
    *opt++ = 5;
    *opt++ = 'A';
    *opt++ = 'T';
    *opt++ = 'A';
    *opt++ = 'R';
    *opt++ = 'I';
    if (type == 3) {
      *opt++ = 50;
      *opt++ = 4;
      put32(opt, offer);
      opt += 4;
      *opt++ = 54;
      *opt++ = 4;
      put32(opt, dhcp_server);
      opt += 4;
    }
    *opt++ = 55;
    *opt++ = 2;
    *opt++ = 1;
    *opt++ = 3;
    *opt = 255;
    ip = 0;
    put16(frame_out + 34, 68);
    put16(frame_out + 36, 67);
    put16(frame_out + 38, 308);
    put16(frame_out + 40, 0);
    make_ip(0, 0xFFFFFFFFUL, 17, 308);
    dhcp_length = 0;
    send_frame(frame_out, 342);
    for (start = HZ_200; HZ_200 - start < 500;) {
      receive_frame();
      if (dhcp_length > 244 && dhcp_reply[0] == 2 && get32(dhcp_reply + 4) == xid &&
          get32(dhcp_reply + 236) == 0x63825363UL) {
        int reply_type = 0;
        u32 mask = 0, router = 0, who = 0;
        const u8 *p = dhcp_reply + 240, *end = dhcp_reply + dhcp_length;
        while (p < end && *p != 255) {
          if (!*p) {
            p++;
            continue;
          }
          if (*p == 53) reply_type = p[2];
          if (*p == 1) mask = get32(p + 2);
          if (*p == 3) router = get32(p + 2);
          if (*p == 54) who = get32(p + 2);
          p += p[1] + 2;
        }
        dhcp_length = 0;
        if (reply_type == 2 && type == 1) {
          offer = get32(dhcp_reply + 16);
          dhcp_server = who;
          type = 3;
          attempt = 0;
          break;
        }
        if (reply_type == 5 && type == 3) {
          ip = get32(dhcp_reply + 16);
          net_mask = mask ? mask : 0xFFFFFF00UL;
          gateway = router;
          dhcp_buffer = 0;
          return 1;
        }
        if (reply_type == 6) {
          type = 1;
          break;
        }
      }
    }
  }
  dhcp_buffer = 0;
  return 0;
}

/* Finds the card and gets an address. 0: fine, 1: no card, 3: no address. */
int net_start(u32 fixed_ip)
{
  u8 rom[12], attempt[4], pattern[4];
  int i, error = 0;
  s32 cache;
  if (card_open) return 0;
  if (nic_probe()) return 1;
  cache = data_cache_off();
  card_save();
  i = RD(RESET);
  WR(RESET, i);
  wait_ticks(4);
  if (!wait_isr(0x80)) error = 1;
  WR(CR, 0x21);
  wait_ticks(2);
  if ((RD(CR) & 0x3F) != 0x21) error = 1;
  if (!error) {
    WR(DCR, 0x48);
    WR(RCR, 0x20);
    WR(TCR, 2);
    /* write four bytes and read them back: is this really our card? */
    pattern[0] = 0x4E;
    pattern[1] = 0xA5;
    pattern[2] = 0x5A;
    pattern[3] = 0xFF;
    remote_dma(TX_PAGE << 8, 4, 0x12);
    nic_write_bytes(pattern, 4);
    wait_isr(0x40);
    card_read(TX_PAGE << 8, attempt, 4);
    if (!same_bytes(pattern, attempt, 4)) error = 1;
  }
  if (!error) {
    card_read(0, rom, 12);
    for (i = 0; i < 12; i += 2)
      if (rom[i] != rom[i + 1]) break;
    {
      /* the address already in use, or else the one of the card (its bytes are doubled on some cards) */
      int rom_doubled = i == 12;
      for (i = 0; i < 6; i++) mac[i] = saved_card[15] ? saved_card[8 + i] : rom[rom_doubled ? 2 * i : i];
    }
    /* no valid address: make one */
    if (mac[0] & 1) {
      mac[0] = 2;
      mac[1] = 'A';
      mac[2] = 'T';
      mac[3] = 'A';
      mac[4] = 'R';
      mac[5] = 'I';
    }
    card_setup();
    card_open = 1;
    if (fixed_ip) {
      ip = fixed_ip;
      net_mask = 0xFFFFFF00UL;
      gateway = 0;
    } else if (!dhcp()) {
      card_restore();
      card_open = 0;
      error = 3;
    }
    net_ip = ip;
  }
  data_cache_back(cache);
  return error;
}

void net_stop(void)
{
  s32 cache;
  if (!card_open) return;
  cache = data_cache_off();
  card_restore();
  card_open = 0;
  data_cache_back(cache);
}

/* Opens the connection, sends the request and skips the HTTP header. 1 if the server answered "200". */
int net_open(u32 server, u16 server_port, const char *request)
{
  u32 start;
  int k, length, ok = 0, newlines = 0, resent = 0;
  s32 cache = data_cache_off();
  static u16 last_port;
  u8 byte;
  peer_ip = server;
  peer_port = server_port;
  if (!last_port) last_port = HZ_200;
  last_port = 0xC000 | ((last_port + 1) & 0x3FFF);
  local_port = last_port;
  tcp_seq = HZ_200 * 64021UL;
  tcp_ack = 0;
  largest_segment = 0;
  gap_seen = 0;
  sack_ok = 0;
  early[0].length = early[1].length = 0;
  spare_count = 0;
  user_wants = 0;
  ack_now = 0;
  tcp_state = 0;
  rx_filter = 4;
  WR(RCR, 4);
  neighbour = (server ^ ip) & net_mask && gateway ? gateway : server;
  neighbour_known = 0;
  for (k = 0; k < 5 && !neighbour_known; k++) {
    send_arp(1, 0, neighbour);
    for (start = HZ_200; HZ_200 - start < 100 && !neighbour_known;) receive_frame();
  }
  if (!neighbour_known) goto finish;
  tcp_state = 1;
  for (k = 0; k < 4 && tcp_state == 1; k++) {
    send_tcp(TCP_SYN, 0, 0);
    for (start = HZ_200; HZ_200 - start < 200 && tcp_state == 1;) receive_frame();
  }
  if (tcp_state != 2) goto finish;
  for (length = 0; request[length]; length++);
  user_dest = &byte;
  user_wants = 0;
  send_tcp(TCP_ACK | TCP_PSH, (const u8 *)request, length);
  tcp_seq += length;
  /* "200" in the first line, then an empty line */
  for (start = HZ_200, k = 0; HZ_200 - start < 2000;) {
    if (spare_count) {
      byte = spare[spare_index++];
      spare_count--;
      if (k == 9 && byte != '2') goto finish;
      k++;
      if (byte == '\n') {
        if (++newlines == 2) {
          ok = 1;
          break;
        }
      } else if (byte != '\r')
        newlines = 0;
    } else if (tcp_state != 2)
      goto finish;
    else if (!receive_frame() && !k && HZ_200 - start > 300 && resent < 3) {
      resent++;
      tcp_seq -= length;
      send_tcp(TCP_ACK | TCP_PSH, (const u8 *)request, length);
      tcp_seq += length;
      start += 300;
    }
  }
finish:
  if (ok) {
    rx_filter = 0;
    WR(RCR, 0);
  }
  if (!ok) {
    if (tcp_state == 2) send_tcp(TCP_ACK | TCP_RST, 0, 0);
    tcp_state = 0;
  }
  data_cache_back(cache);
  return ok;
}

/* Reads "size" bytes of the answer. Returns less at the end of the stream or if the server stays silent for 10
   seconds. */
s32 net_read(u8 *buffer, s32 size)
{
  s32 cache = data_cache_off(), part;
  u32 last = HZ_200;
  user_dest = buffer;
  user_wants = size;
  if (spare_count) {
    part = spare_count > size ? size : spare_count;
    copy_bytes(buffer, spare + spare_index, part);
    spare_index += part;
    spare_count -= part;
    user_dest += part;
    user_wants -= part;
  }
  deliver_early();
  while (user_wants && (tcp_state == 2)) {
    s32 before = user_wants;
    receive_frame();
    if (user_wants != before)
      last = HZ_200;
    else if (HZ_200 - last > SILENCE_MAX) {
      tcp_state = 4;
      break;
    } else if (HZ_200 - last > 60 && !((HZ_200 - last) % 60)) {
      send_tcp(TCP_ACK, 0, 0);
      wait_ticks(1);
    }
  }
  size -= user_wants;
  user_wants = 0;
  data_cache_back(cache);
  return size;
}

/* Ends the connection, politely or not. */
void net_close(void)
{
  s32 cache = data_cache_off();
  if (tcp_state == 2 || tcp_state == 3) send_tcp(TCP_ACK | TCP_RST, 0, 0);
  tcp_state = 0;
  spare_count = 0;
  rx_filter = 4;
  WR(RCR, 4);
  data_cache_back(cache);
}
