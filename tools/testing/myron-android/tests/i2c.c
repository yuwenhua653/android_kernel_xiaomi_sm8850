#include <assert.h>
#include <stdbool.h>
#include <stdio.h>

#define I2C_M_RD 1
#define I2C_M_DMA_SAFE 0x200
struct i2c_msg { unsigned addr, flags, len; unsigned char *buf; };

/* DRIVER FUNCTIONS */

int main(void)
{
    unsigned char reg = 0x06;
    struct i2c_msg msg[] = {{0x55, 0, 1, &reg}, {0x55, I2C_M_RD, 16, NULL}};
    assert(myron_i2c_messages_allowed(false, msg, 2));
    reg = 0x2a; msg[1].len = 6;
    assert(myron_i2c_messages_allowed(false, msg, 2));
    assert(!myron_i2c_messages_allowed(false, msg, 1));
    assert(!myron_i2c_messages_allowed(true, msg, 2));
    reg = 0x06;
    assert(!myron_i2c_messages_allowed(false, msg, 2));
    for (unsigned addr = 0x34; addr <= 0x36; addr++) {
        msg[0].addr = msg[1].addr = addr;
        assert(myron_i2c_messages_allowed(true, msg, 1));
        assert(myron_i2c_messages_allowed(true, msg, 2));
        assert(!myron_i2c_messages_allowed(false, msg, 2));
    }
    msg[1].addr = 0x37;
    assert(!myron_i2c_messages_allowed(true, msg, 2));
    msg[1].addr = 0x34; msg[0].flags = 0x10;
    assert(!myron_i2c_messages_allowed(true, msg, 2));
    assert(!myron_i2c_messages_allowed(true, NULL, 0));
    puts("PASS separate QUP1 gauge reads and QUP3 amplifier reads/writes");
}
