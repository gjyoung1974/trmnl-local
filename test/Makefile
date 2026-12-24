# Host tests for the terminal emulator, the drawing code, the WSPR map, the
# GitHub screen, the forecast screen and the settings menu: plain cc. The last two need cJSON, which comes with
# ESP-IDF (the top-level Makefile passes CJSON); without it they are skipped.
CC     ?= cc
CFLAGS ?= -O1 -g -Wall -Wextra -fsanitize=address,undefined
CJSON  ?=

TERM := ../main/term.c ../main/font.c ../main/term.h ../main/font.h ../main/board.h
GFX := ../main/gfx.c ../main/assets.c ../main/gfx.h ../main/assets.h ../main/board.h
TESTS := out/test_term out/test_gfx out/test_wspr out/test_github out/test_muf out/test_space out/test_hn out/test_xkcd out/test_sky out/test_sat out/test_aurora
ifneq ($(wildcard $(CJSON)/cJSON.c),)
TESTS += out/test_weather out/test_menu
endif

# Also leaves out/screen.pbm and out/weather.pbm, pictures of the rendered
# terminal demo screen, the WSPR map, the GitHub screen, the MUF map, space weather, Hacker News,
# the comic and the forecast.
all: $(TESTS)
	./out/test_term out/screen.pbm
	./out/test_gfx
	./out/test_wspr out/wspr.pbm
	./out/test_github out/github.pbm
	./out/test_muf out/muf.pbm
	./out/test_space out/space.pbm
	./out/test_hn out/hn.pbm
	./out/test_xkcd out/xkcd.pbm
	./out/test_sky out/sky.pbm
	./out/test_sat out/sat.pbm
	./out/test_aurora out/aurora.pbm
ifneq ($(filter out/test_weather,$(TESTS)),)
	./out/test_weather out/weather.pbm
	./out/test_menu
else
	@echo "skipped the forecast and menu tests: no cJSON (run make setup, or pass CJSON=dir)"
endif

out/test_term: test_term.c $(TERM)
	@mkdir -p out
	$(CC) $(CFLAGS) -I../main -o $@ test_term.c ../main/term.c ../main/font.c

out/test_gfx: test_gfx.c $(GFX)
	@mkdir -p out
	$(CC) $(CFLAGS) -I../main -o $@ test_gfx.c ../main/gfx.c ../main/assets.c

out/test_wspr: test_wspr.c wspr.tsv ../main/wspr.c ../main/wspr.h ../main/map.c ../main/map.h ../main/mapdata.c $(GFX)
	@mkdir -p out
	$(CC) $(CFLAGS) -I../main -o $@ test_wspr.c ../main/wspr.c ../main/map.c ../main/mapdata.c ../main/gfx.c \
	  ../main/assets.c -lm

out/test_github: test_github.c github_repos.json github_issues.json ../main/github.c ../main/github.h \
                 ../main/jscan.c ../main/jscan.h ../main/httpdate.c ../main/httpdate.h $(GFX)
	@mkdir -p out
	$(CC) $(CFLAGS) -I../main -o $@ test_github.c ../main/github.c ../main/jscan.c ../main/httpdate.c ../main/gfx.c \
	  ../main/assets.c

out/test_muf: test_muf.c muf.geojson ../main/muf.c ../main/muf.h ../main/jscan.c ../main/jscan.h ../main/httpdate.c \
              ../main/httpdate.h ../main/map.c ../main/map.h ../main/mapdata.c $(GFX)
	@mkdir -p out
	$(CC) $(CFLAGS) -I../main -o $@ test_muf.c ../main/muf.c ../main/jscan.c ../main/httpdate.c ../main/map.c \
	  ../main/mapdata.c ../main/gfx.c ../main/assets.c -lm

out/test_space: test_space.c $(wildcard space_*) ../main/space.c ../main/space.h ../main/jscan.c ../main/jscan.h \
                ../main/httpdate.c ../main/httpdate.h $(GFX)
	@mkdir -p out
	$(CC) $(CFLAGS) -I../main -o $@ test_space.c ../main/space.c ../main/jscan.c ../main/httpdate.c ../main/gfx.c \
	  ../main/assets.c -lm

out/test_hn: test_hn.c hn.json ../main/hn.c ../main/hn.h ../main/jscan.c ../main/jscan.h $(GFX)
	@mkdir -p out
	$(CC) $(CFLAGS) -I../main -o $@ test_hn.c ../main/hn.c ../main/jscan.c ../main/gfx.c ../main/assets.c

out/test_xkcd: test_xkcd.c xkcd.json xkcd.png ../main/xkcd.c ../main/xkcd.h ../main/png.c ../main/png.h \
               ../main/jscan.c ../main/jscan.h $(GFX)
	@mkdir -p out
	$(CC) $(CFLAGS) -I../main -o $@ test_xkcd.c ../main/xkcd.c ../main/png.c ../main/jscan.c ../main/gfx.c \
	  ../main/assets.c

out/test_sky: test_sky.c ../main/sky.c ../main/sky.h $(GFX)
	@mkdir -p out
	$(CC) $(CFLAGS) -I../main -o $@ test_sky.c ../main/sky.c ../main/gfx.c ../main/assets.c -lm

out/test_sat: test_sat.c sat.tle ../main/sat.c ../main/sat.h ../main/orbit.c ../main/orbit.h ../main/httpdate.c $(GFX)
	@mkdir -p out
	$(CC) $(CFLAGS) -I../main -o $@ test_sat.c ../main/sat.c ../main/orbit.c ../main/httpdate.c ../main/gfx.c \
	  ../main/assets.c -lm

out/test_aurora: test_aurora.c ../main/aurora.c ../main/aurora.h ../main/jscan.c ../main/jscan.h ../main/map.h \
                 ../main/mapdata.c $(GFX)
	@mkdir -p out
	$(CC) $(CFLAGS) -I../main -o $@ test_aurora.c ../main/aurora.c ../main/jscan.c ../main/mapdata.c ../main/gfx.c \
	  ../main/assets.c -lm

out/test_weather: test_weather.c forecast.json ../main/weather.c ../main/weather.h $(GFX)
	@mkdir -p out
	$(CC) $(CFLAGS) -I../main -I$(CJSON) -o $@ test_weather.c ../main/weather.c ../main/gfx.c ../main/assets.c \
	  $(CJSON)/cJSON.c -lm

out/test_menu: test_menu.c ../main/menu.c ../main/menu.h ../main/settings.h ../main/weather.c ../main/weather.h $(GFX)
	@mkdir -p out
	$(CC) $(CFLAGS) -I../main -I$(CJSON) -o $@ test_menu.c ../main/menu.c ../main/weather.c ../main/gfx.c ../main/assets.c \
	  $(CJSON)/cJSON.c -lm

.DEFAULT_GOAL := all
.PHONY: all clean
clean:
	rm -rf out
