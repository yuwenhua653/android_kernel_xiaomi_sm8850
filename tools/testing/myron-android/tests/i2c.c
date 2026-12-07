#include <assert.h>
#include <stdbool.h>
#include <stdio.h>

#define I2C_M_RD 1
#define I2C_M_DMA_SAFE 0x200
struct i2c_msg { unsigned addr, flags, len; unsigned char *buf; };

/* DRIVER TYPES */
/* DRIVER FUNCTIONS */

int main(void)
{
    unsigned char reg = 0x06;
    struct i2c_msg msg[] = {{0x55, 0, 1, &reg}, {0x55, I2C_M_RD, 16, NULL}};
    assert(myron_i2c_messages_allowed(MYRON_I2C_GAUGE, msg, 2));
    reg = 0x2a; msg[1].len = 6;
    assert(myron_i2c_messages_allowed(MYRON_I2C_GAUGE, msg, 2));
    assert(!myron_i2c_messages_allowed(MYRON_I2C_GAUGE, msg, 1));
    assert(!myron_i2c_messages_allowed(MYRON_I2C_SPEAKERS, msg, 2));
    reg = 0x06;
    assert(!myron_i2c_messages_allowed(MYRON_I2C_GAUGE, msg, 2));
    for (unsigned addr = 0x34; addr <= 0x36; addr++) {
        msg[0].addr = msg[1].addr = addr;
        assert(myron_i2c_messages_allowed(MYRON_I2C_SPEAKERS, msg, 1));
        assert(myron_i2c_messages_allowed(MYRON_I2C_SPEAKERS, msg, 2));
        assert(!myron_i2c_messages_allowed(MYRON_I2C_GAUGE, msg, 2));
    }
    msg[1].addr = 0x37;
    assert(!myron_i2c_messages_allowed(MYRON_I2C_SPEAKERS, msg, 2));
    msg[1].addr = 0x34; msg[0].flags = 0x10;
    assert(!myron_i2c_messages_allowed(MYRON_I2C_SPEAKERS, msg, 2));
    assert(!myron_i2c_messages_allowed(MYRON_I2C_SPEAKERS, NULL, 0));
    for (int bus = MYRON_I2C_CAMERA_SE0; bus <= MYRON_I2C_CAMERA_SE1; bus++) {
        int first = bus == MYRON_I2C_CAMERA_SE0;
        unsigned sensor = first ? 0x36 : 0x10;
        unsigned eeprom = first ? 0x50 : 0x51;
        msg[0] = (struct i2c_msg){sensor, 0, 3, &reg};
        msg[1] = (struct i2c_msg){sensor, I2C_M_RD, 1, NULL};
        assert(myron_i2c_messages_allowed(bus, msg, 1));
        assert(myron_i2c_messages_allowed(bus, msg, 2));
        msg[0].addr = msg[1].addr = eeprom;
        assert(myron_i2c_messages_allowed(bus, msg, 2));
        assert(!myron_i2c_messages_allowed(bus, msg, 1));
        assert(myron_i2c_messages_allowed(bus, msg + 1, 1));
        msg[0].len = 5;
        assert(!myron_i2c_messages_allowed(bus, msg, 2));
        msg[0].len = 2; msg[1].addr = sensor;
        assert(!myron_i2c_messages_allowed(bus, msg, 2));
        msg[0].addr = first ? 0x10 : 0x36;
        assert(!myron_i2c_messages_allowed(bus, msg, 1));
        msg[0].addr = sensor; msg[0].flags = 0x10;
        assert(!myron_i2c_messages_allowed(bus, msg, 1));
    }
    unsigned char data[256] = {0};
    msg[0] = (struct i2c_msg){0x55, 0, 1, &reg};
    msg[1] = (struct i2c_msg){0x55, I2C_M_RD, 32, data};
    assert(myron_i2c_messages_allowed(MYRON_I2C_MCA_NATIVE, msg, 2));
    assert(!myron_i2c_messages_allowed(MYRON_I2C_GAUGE, msg, 2));
    msg[0].len = 3;
    assert(myron_i2c_messages_allowed(MYRON_I2C_MCA_NATIVE, msg, 1));
    assert(!myron_i2c_messages_allowed(MYRON_I2C_GAUGE, msg, 1));
    msg[0].addr = 0x6e; msg[0].len = 3;
    assert(myron_i2c_messages_allowed(MYRON_I2C_MCA_NATIVE, msg, 1));
    msg[0].addr = 0x77; msg[0].len = 2;
    assert(myron_i2c_messages_allowed(MYRON_I2C_MCA_NATIVE, msg, 1));
    msg[0].addr = 0x6f;
    assert(!myron_i2c_messages_allowed(MYRON_I2C_MCA_NATIVE, msg, 1));
    msg[0].addr = 0x55; msg[0].len = 1;
    msg[1].addr = 0x6e;
    assert(!myron_i2c_messages_allowed(MYRON_I2C_MCA_NATIVE, msg, 2));
    msg[1].addr = 0x55; msg[1].len = 0;
    assert(!myron_i2c_messages_allowed(MYRON_I2C_MCA_NATIVE, msg, 2));
    puts("PASS shared gauge, isolated camera/amplifier buses, native board charger transaction shapes");
}
