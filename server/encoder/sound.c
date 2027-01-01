/* CineTOS - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later

   Sound: signed 8-bit samples at 25033 Hz, the DMA rate of the STE. */

#define NOISE_SHAPING .4

/* 16-bit sample -> 8 bits. The rounding error is carried to the next sample, which pushes the noise towards high
   frequencies, and a little randomness keeps it from following the sound (rough quiet passages). True silence stays
   silent. */
static int to_8_bits(int sample)
{
  static double last_error;
  static uint32_t random = 1;
  static int zeros;
  if (!sample) {
    if (++zeros > 200) {
      last_error = 0;
      return 0;
    }
  } else
    zeros = 0;
  random = random * 1664525 + 1013904223;
  double dither = ((int)(random >> 16 & 255) - (int)(random >> 24)) / 256.,
         wanted = sample - NOISE_SHAPING * last_error, scaled = wanted / 256. + dither * .5;
  int out = (int)floor(scaled + .5);
  out = out > 127 ? 127 : out < -128 ? -128 : out;
  double error = out * 256. - wanted;
  if (error > 512) error = 512;
  if (error < -512) error = -512;
  last_error = error;
  return out;
}
