/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   Reading from the server, by one of two ways: through the CosmosEx, which does the network work for us, or through a
   NetUSBee card, with our own small TCP/IP (net.c). The rest of the program does not see the difference. */

static struct {
  u8 *buffer;
  s32 length, result;
} net_req;

static char http_request[200];

/* Supervisor wrappers around net.c. Supexec has no arguments: they go through net_req. */
static s32 do_net_start(void)
{
  net_req.result = net_start(fixed_ip);
  return 0;
}

static s32 do_net_stop(void)
{
  net_stop();
  return 0;
}

static s32 do_net_open(void)
{
  net_req.result = net_open(server_ip, server_port, http_request);
  return 0;
}

static s32 do_net_read(void)
{
  net_req.result = net_read(net_req.buffer, net_req.length);
  return 0;
}

static s32 do_net_close(void)
{
  net_close();
  return 0;
}

/* "a.b.c.d:port" -> address and port (80 if missing). */
static u32 parse_address(const char *p, u16 *port)
{
  u32 address = 0, number = 0;
  for (;; p++) {
    if (*p >= '0' && *p <= '9')
      number = number * 10 + *p - '0';
    else {
      address = address << 8 | (number & 255);
      number = 0;
      if (*p != '.') break;
    }
  }
  if (port) {
    *port = 80;
    if (*p == ':') {
      number = 0;
      while (*++p >= '0' && *p <= '9') number = number * 10 + *p - '0';
      *port = number;
    }
  }
  return address;
}

/* http://server/path -> HTTP request. n=1 asks the server for the data alone, without the .AU header made for the
   CosmosEx. */
static int open_by_network(const char *url)
{
  int i = 7, length = 0, has_query = 0;
  const char *piece = "GET ";
  while (url[i] != '/') i++;
  while (*piece) http_request[length++] = *piece++;
  for (; url[i]; i++) {
    if (url[i] == '?') has_query = 1;
    http_request[length++] = url[i];
  }
  http_request[length++] = has_query ? '&' : '?';
  for (piece = "n=1 HTTP/1.0\r\n\r\n"; *piece;) http_request[length++] = *piece++;
  http_request[length] = 0;
  supexec(do_net_open);
  stream_id = net_req.result ? 9 : 0;
  return (int)net_req.result;
}

static u32 clock_now, prepare_start;

/* Supervisor. 200 Hz counter of the TOS. */
static s32 read_clock(void)
{
  clock_now = HZ_200;
  return 0;
}

/* Supervisor. */
static s32 wait_80ms(void)
{
  u32 t = HZ_200;
  while (HZ_200 - t < 16);
  return 0;
}

/* Asks the CosmosEx to open the address, as if it were a music file (its "media streaming" module), then waits for
   the data. */
static int open_by_cosmosex(const char *url)
{
  int n, handle;
  memset(sector, 0, 512);
  memcpy(sector, "CEMP\0\1\303\222\0\2\0\1\0\377", 14);
  for (n = 0; url[n]; n++) sector[14 + n] = url[n];
  handle = ce_command(0, 6, 1, 0, sector, 1);
  if (handle < 1 || handle > 8) return 0;
  stream_id = handle;
  supexec(wait_80ms);
  if (ce_command(1, 6, 2, handle, sector, 1)) {
    ce_command(1, 6, 4, handle, sector, 1);
    stream_id = 0;
    return 0;
  }
  return 1;
}

/* Opens "http://server/path". 1 if it worked. */
static int stream_open(const char *url) { return use_network ? open_by_network(url) : open_by_cosmosex(url); }

static void stream_close(void)
{
  if (use_network) {
    supexec(do_net_close);
    stream_id = 0;
  } else if (stream_id)
    ce_command(1, 6, 4, stream_id, sector, 1);
  stream_id = 0;
}

/* Reads "size" bytes (a multiple of 512). By CosmosEx, in pieces of 32768 down to 512 bytes. Returns the number of
   bytes read. */
static s32 stream_read(u8 *buffer, s32 size)
{
  s32 done = 0;
  if (use_network) {
    net_req.buffer = buffer;
    net_req.length = size;
    supexec(do_net_read);
    return net_req.result;
  }
  while (done < size) {
    int shift = 6;
    while ((512L << shift) > size - done) shift--;
    if (ce_command(1, 6, 3, (shift << 5) | stream_id, buffer + done, 1 << shift)) break;
    done += 512L << shift;
  }
  return done;
}

/* Opens an address, reads "n" bytes into "sector", closes. 1 if everything came. */
static int fetch(const char *url, int n)
{
  int ok;
  if (!stream_open(url)) return 0;
  ok = stream_read(sector, n) == n;
  stream_close();
  return ok;
}
