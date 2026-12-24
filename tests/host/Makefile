# Host unit tests Phase 2 (PC/WSL, not PS4):  make -C tests/host run
CXX      := g++
CC       := gcc
CXXFLAGS := -std=c++17 -O2 -Wall -Wextra -MMD -MP -I../../source -I../../source/third_party/cJSON
CFLAGS   := -O2 -Wall -I../../source/third_party/cJSON

BUILD  := build
SRCS   := test_main.cpp \
          ../../source/app/settings.cpp \
          ../../source/app/i18n.cpp \
          ../../source/app/updater_parse.cpp \
          ../../source/app/web_parse.cpp \
          ../../source/app/job_db.cpp \
          ../../source/app/logger.cpp \
          ../../source/storage/paths.cpp \
          ../../source/platform/util_fs.cpp \
          ../../source/platform/qr_code.cpp \
          ../../source/download/multipart.cpp \
          ../../source/installer/pkg_verify.cpp \
          ../../source/telegram/telegram_parse.cpp \
          ../../source/telegram/commands.cpp \
          ../../source/resolver/mediafire_parse.cpp \
          ../../source/ui/job_menu.cpp
OBJS   := $(patsubst ../../source/%.cpp,$(BUILD)/%.o,$(filter ../../source/%.cpp,$(SRCS))) \
          $(BUILD)/test_main.o
CJSON_O := $(BUILD)/cJSON.o

all: $(BUILD)/test_host

$(BUILD):
	mkdir -p $(BUILD)/app $(BUILD)/storage $(BUILD)/platform

$(CJSON_O): ../../source/third_party/cJSON/cJSON.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: ../../source/%.cpp | $(BUILD)
	mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_main.o: test_main.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/test_host: $(OBJS) $(CJSON_O)
	$(CXX) $(CXXFLAGS) $^ -o $@

run: $(BUILD)/test_host
	./$(BUILD)/test_host

clean:
	rm -rf $(BUILD)

# Generated header dependencies (-MMD -MP): without these, editing a
# header mixes stale and fresh objects (ABI layout mismatch segfaults).
-include $(OBJS:.o=.d) $(CJSON_O:.o=.d)
