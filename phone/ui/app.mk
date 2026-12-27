ifndef FRUITBASKET_DIR
$(error Set FRUITBASKET_DIR to the FruitBasket v0.3.7 checkout)
endif
export FRUITBASKET_DIR
export PYTHONUTF8 := 1
APP_CFLAGS += -I../common -I../../src/common -I../../src/resident
APP_SRCS += ../common/peo_client.c
APP_DEPS += ../ui/presentation.h ../common/peo_client.h ../../src/common/peo_phone.h ../../src/common/peo_phone_wire.h
APP_DEPS += ../../src/common/peo_gang_weapons.h ../../src/common/peo_gang_phase.h ../../src/common/peo_gang_factions.h
include $(FRUITBASKET_DIR)/sdk/app.mk

$(LAYOUT_OUTPUTS): ../ui/peo_layout.py ../../Makefile icon.png
# The SDK test target gets its simulated transport from test.c, even if
# the same make invocation also builds a production ELF.
$(B)/desktop-test: private APP_SRCS :=
$(B)/desktop-test: $(APP_DEPS) ../ui/fixture.h
