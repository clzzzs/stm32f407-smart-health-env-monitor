#ifndef DRV_DHT20_H
#define DRV_DHT20_H
#include <stdint.h>
#define DHT_ADDR 0x38u
typedef enum { DHT_OK, DHT_IO, DHT_CRC, DHT_BUSY, DHT_UNCAL } DhtResult;
uint8_t dht20_crc(const uint8_t *bytes, unsigned len);
DhtResult dht20_decode(const uint8_t frame[7], float *t, float *rh);
DhtResult dht20_init(void);
DhtResult dht20_measure(float *t, float *rh);
#endif
