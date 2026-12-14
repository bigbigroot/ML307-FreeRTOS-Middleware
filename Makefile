CELL := Middleware/Cellular
UTILITY := Middleware/Utility
CPPFLAGS += -I$(CELL)/AT -I$(CELL)/Include -I$(CELL)/Port -I$(CELL)/Tests -DCFG_CELLULAR_SYNC_MS=32
CFLAGS += -std=c11 -Wall -Wextra -Werror -pedantic
SRC := $(wildcard $(CELL)/Core/*.c $(CELL)/AT/*.c $(CELL)/Modem/ML307/*.c) $(UTILITY)/ring_buffer.c
.PHONY: test clean
test:
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread $(SRC) $(CELL)/Tests/*.c -o build/test
	./build/test
	$(CC) $(CPPFLAGS) $(CFLAGS) -I$(CELL)/Tests/FreeRTOS $(CELL)/Port/cellular_port_freertos.c $(CELL)/Tests/FreeRTOS/test_freertos.c -o build/test_freertos
	./build/test_freertos
	$(CC) $(CFLAGS) -I$(UTILITY) $(UTILITY)/ring_buffer.c $(UTILITY)/Tests/test_ring_buffer.c -o build/test_ring_buffer
	./build/test_ring_buffer
clean:
	rm -f build/test build/test_freertos build/test_ring_buffer build/port.o
