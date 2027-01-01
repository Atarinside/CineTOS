/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   CosmosEx: it is a hard disk for the ACSI port, which also understands commands of its own ("CE" + module number).
   The commands used here are those of its media player module; they were written by Jookie and Thomas Bernard. */

/* Waits for the ACSI interrupt line. -1 if nothing comes before the timeout (in 1/200 s). */
static int wait_hdc(u32 timeout)
{
  u32 start = HZ_200;
  while (*(volatile u8 *)0xFFFFFA01UL & 0x20)
    if (HZ_200 - start > timeout) return -1;
  return 0;
}

/* Supervisor. One ACSI command of 6 bytes, with a DMA transfer of "sectors" sectors. Returns the status byte, or 0x101:
 * command not received; 0x102: command received, but no answer in time. */
static int acsi_command(int reading, const u8 *command, u8 *buffer, int sectors, u32 timeout)
{
  int i, status;
  u32 start = HZ_200, address = (u32)buffer;
  u16 write_bit = reading ? 0 : 0x100;
  while (FLOCK)
    if (HZ_200 - start > 400) return 0x101;
  /* the floppy and hard disk drivers stay away from the DMA chip */
  FLOCK = -1;
  status = 0x101;
  /* DMA address, low byte first */
  *(volatile u8 *)0xFFFF860DUL = address;
  *(volatile u8 *)0xFFFF860BUL = address >> 8;
  *(volatile u8 *)0xFFFF8609UL = address >> 16;
  DMA_MODE = 0x88;
  DMA_DATA = command[0];
  DMA_MODE = 0x8A;
  if (wait_hdc(20)) goto leave;
  for (i = 1; i < 5; i++) {
    DMA_DATA = command[i];
    DMA_MODE = 0x8A;
    if (wait_hdc(20)) goto leave;
  }
  /* toggling the direction bit empties the DMA FIFO */
  DMA_MODE = (write_bit ^ 0x100) | 0x90;
  DMA_MODE = write_bit | 0x90;
  DMA_DATA = sectors;
  DMA_MODE = write_bit | 0x8A;
  DMA_DATA = command[5];
  DMA_MODE = write_bit;
  if (wait_hdc(timeout)) {
    status = 0x102;
    goto leave;
  }
  DMA_MODE = write_bit | 0x8A;
  status = DMA_DATA & 0xFF;
leave:
  DMA_MODE = 0x80;
  FLOCK = 0;
  /* the DMA wrote behind the back of the data cache */
  if (reading && cpu_type >= 30) flush_cache_030();
  return status;
}

/* Arguments of ce_execute(), which runs through Supexec */
static struct {
  int reading, command, module, argument, sectors, status;
  u8 *buffer;
} ce_req;

/* Supervisor. Sends the command of ce_req to the CosmosEx, with retries. */
static s32 ce_execute(void)
{
  volatile u8 bytes[6];
  u8 *command = (u8 *)bytes;
  int try_no, retry = 0;
  u32 start;
  for (try_no = 0; try_no < 20; try_no++) {
    command[0] = ce_acsi_id << 5;
    command[1] = 'C';
    command[2] = 'E';
    command[3] = ce_req.module | retry;
    command[4] = ce_req.command;
    command[5] = ce_req.argument;
    ce_req.status = acsi_command(ce_req.reading, command, ce_req.buffer, ce_req.sectors, 240);
    if (ce_req.status < 0x100) break;
    if (ce_req.status == 0x102) {
      if (!ce_req.reading) break;
      /* command received, answer late: the CosmosEx has kept it, 0x80 asks for it again */
      retry = 0x80;
    } else if (try_no > 3 && !retry)
      break;
    start = HZ_200;
    while (HZ_200 - start < 10);
  }
  return ce_req.status;
}

/* Same, from user mode. */
static int ce_command(int reading, int module, int command, int argument, u8 *buffer, int sectors)
{
  ce_req.reading = reading;
  ce_req.module = module;
  ce_req.command = command;
  ce_req.argument = argument;
  ce_req.buffer = buffer;
  ce_req.sectors = sectors;
  supexec(ce_execute);
  return ce_req.status;
}

/* 1: NetUSBee, 0: CosmosEx */
static int use_network;
static u32 server_ip, fixed_ip;
static u16 server_port;

/* Tries the 8 ACSI numbers and looks for the signature of the CosmosEx. */
static int find_cosmosex(void)
{
  static const char signature[] = "CosmosEx translated disk";
  int device, i;
  for (device = 0; device < 8; device++) {
    ce_acsi_id = device;
    memset(sector, 0, 512);
    if (ce_command(1, 3, 0, 0, sector, 1) == 0) {
      for (i = 0; i < 24 && sector[i] == (u8)signature[i]; i++);
      if (i == 24) return 1;
    }
  }
  return 0;
}
