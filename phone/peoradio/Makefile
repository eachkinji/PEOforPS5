APP := peoradio
APP_DEPS := files.h ../../src/common/peo_radio.h
include ../ui/app.mk

# Desktop fixtures use relative paths inside the build/test working directory.
$(B)/desktop-test: private APP_CFLAGS += -DPEO_RADIO_DESKTOP
