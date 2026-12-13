CELL := Middleware/Cellular
CPPFLAGS += -I$(CELL)/AT -I$(CELL)/Include -I$(CELL)/Port -I$(CELL)/Tests -DCFG_CELLULAR_SYNC_MS=32
CFLAGS += -std=c11 -Wall -Wextra -Werror -pedantic
SRC := $(wildcard $(CELL)/Core/*.c $(CELL)/AT/*.c $(CELL)/Modem/ML307/*.c)
.PHONY: test clean
test:
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SRC) $(CELL)/Tests/*.c -o build/test
	./build/test
clean:
	rm -f build/test
