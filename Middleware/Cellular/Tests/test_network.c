/**
 * @file test_network.c
 * @brief Boot and data-context acceptance at the public API and serial boundary.
 */

/* -------------------------------------------------------------------------------------------- */
/*                                           Includes                                           */
/* -------------------------------------------------------------------------------------------- */
#include "fake.h"
#include <assert.h>
#include <string.h>

/* -------------------------------------------------------------------------------------------- */
/*                                          Functions                                           */
/* -------------------------------------------------------------------------------------------- */

/** Wait one worker turn for command, clear capture, then inject response. */
void fake_exchange(const char *command, const char *response)
{
    cellular_process();
    assert(fake.length == strlen(command) && !memcmp(fake.tx, command, fake.length));
    fake.length = 0;
    fake_feed(response);
    cellular_process();
}

/** Start request id through identification with simulated ML307 firmware. */
static void boot(uint32_t id)
{
    assert(cellular_start(id) == CELLULAR_OK);
    fake_exchange("AT\r", "OK\r\n");
    fake_exchange("ATE0\r", "OK\r\n");
    fake_exchange("AT+CMEE=2\r", "OK\r\n");
    fake_exchange("ATI\r", "Manufacturer\r\nML307\r\nOK\r\n");
    fake_exchange("AT+CGMR\r", "V1.0\r\nOK\r\n");
    fake_exchange("AT+CGSN\r", "000000000000001\r\nOK\r\n");
}

/** Feed a correctly active context with a usable IPv4 address. */
static void data_context(void)
{
    fake_exchange("AT+CGDCONT?\r", "+CGDCONT: 1,\"IP\",\"cmnet\",\"0.0.0.0\",0,0\r\nOK\r\n");
    fake_exchange("AT+CGACT?\r", "+CGACT: 2,0\r\n+CGACT: 1,1\r\nOK\r\n");
    fake_exchange("AT+CGPADDR=1\r", "+CGPADDR: 1,\"10.54.228.217\"\r\nOK\r\n");
}

/** Drive start id through the first usable data context. */
void fake_data_ready(uint32_t id)
{
    boot(id);
    fake_exchange("AT+CPIN?\r", "+CPIN: READY\r\nOK\r\n");
    fake_exchange("AT+CEREG=1\r", "OK\r\n");
    fake_exchange("AT+CEREG?\r", "+CEREG: 1,5\r\nOK\r\n");
    fake_exchange("AT+CSQ\r", "+CSQ: 99,99\r\nOK\r\n");
    data_context();
}

/** Ensure unknown RSSI allows data but only subscriptions permit ONLINE. */
void test_network(void)
{
    fake.booting = true;
    assert(cellular_start(9) == CELLULAR_OK);
    cellular_process();
    assert(fake.power && fake.sim && !fake.length);
    fake.booting = false;
    cellular_process();
    assert(fake.length == 3);
    assert(cellular_stop(10) == CELLULAR_OK);
    cellular_process();
    fake.count = fake.length = 0;
    fake_data_ready(11);
    CellularStatus_t status;
    assert(cellular_get_status(&status) == CELLULAR_OK);
    assert(status.state == CELL_DATA_READY && status.network_status == CELL_NETWORK_DATA_READY);
    assert(status.signal_quality == 99 && !fake.count);
    assert(cellular_stop(12) == CELLULAR_OK);
    cellular_process();
    fake.count = fake.length = 0;
}

/** Exercise absent or locked SIM, denied registration and PDP recovery. */
void test_access_faults(void)
{
    boot(13);
    fake_exchange("AT+CPIN?\r", "+CGPADDR: 1,\"10.1.2.3\"\r\nOK\r\n");
    cellular_process();
    assert(!fake.count && !fake.length);
    fake_feed("+CME ERROR: SIM not inserted\r\n");
    cellular_process();
    assert(fake.count == 1 && fake.events[0].result == CELLULAR_ERR_SIM);
    assert(fake.events[0].raw_error == 10);
    fake.now += 29999;
    cellular_process();
    assert(fake.count == 1 && !fake.length);
    ++fake.now;
    cellular_process();
    assert(fake.count == 2 && fake.events[1].type == CELLULAR_EVT_INIT_DONE);
    assert(fake.events[1].request_id == 13 && fake.events[1].result == CELLULAR_ERR_OFFLINE);
    fake.now += 29999;
    cellular_process();
    assert(!fake.length);
    ++fake.now;
    fake_exchange("AT+CPIN?\r", "+CPIN: SIM PIN\r\nOK\r\n");
    assert(fake.count == 3 && fake.events[2].raw_error == 11);
    fake.now += 60000;
    fake_exchange("AT+CPIN?\r", "+CPIN: READY\r\nOK\r\n");
    fake_exchange("AT+CEREG=1\r", "OK\r\n");
    fake_exchange("AT+CEREG?\r", "+CEREG: 3,3,\"01\",\"1234\",7,0,15\r\nOK\r\n");
    assert(fake.count == 4 && fake.events[3].result == CELLULAR_ERR_NETWORK);
    assert(fake.events[3].raw_error == 15);
    fake.now += 2000;
    fake_exchange("AT+CEREG?\r", "+CEREG: 1,1\r\nOK\r\n");
    fake_exchange("AT+CSQ\r", "+CSQ: 21,0\r\nOK\r\n");
    fake_exchange("AT+CGDCONT?\r", "+CGDCONT: 1,\"IP\",\"bad\"\r\nOK\r\n");
    fake.now += 2000;
    fake_exchange("AT+CGDCONT?\r", "+CGDCONT: 1,\"IP\",\"cmnet\"\r\nOK\r\n");
    fake_exchange("AT+CGACT?\r", "+CGACT: 2,1\r\n+CGACT: 1,0\r\nOK\r\n");
    fake.now += 2000;
    fake_exchange("AT+CGDCONT?\r", "+CGDCONT: 1,\"IP\",\"cmnet\"\r\nOK\r\n");
    fake_exchange("AT+CGACT?\r", "+CGACT: 1,1\r\nOK\r\n");
    fake_exchange("AT+CGPADDR=1\r", "+CGPADDR: 1,\"0.0.0.0\"\r\nOK\r\n");
    assert(fake.count == 7);
    fake.now += 2000;
    data_context();
    CellularStatus_t status;
    assert(cellular_get_status(&status) == CELLULAR_OK && status.state == CELL_DATA_READY);
    assert(status.signal_quality == 21);
    fake_feed("+CEREG: 1\r\n");
    cellular_process();
    assert(cellular_get_status(&status) == CELLULAR_OK);
    assert(status.network_status == CELL_NETWORK_DATA_READY);
    fake_feed("+CEREG: 0\r\n");
    cellular_process();
    assert(cellular_get_status(&status) == CELLULAR_OK);
    assert(status.network_status == CELL_NETWORK_UNKNOWN && status.state == CELL_REGISTER);
    assert(cellular_stop(14) == CELLULAR_OK);
    cellular_process();
    fake.count = fake.length = 0;
}
