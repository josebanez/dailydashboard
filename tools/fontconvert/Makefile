fontconvert: fontconvert.c ../gfxfont.h
	$(CC) -O2 -o $@ fontconvert.c $(shell pkg-config --cflags --libs freetype2 2>/dev/null || echo -I/usr/include/freetype2 -lfreetype) -lm

clean:
	rm -f fontconvert
