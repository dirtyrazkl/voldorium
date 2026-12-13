/* The external pad feed of Voldorium: the 16 bytes at /dev/shm/vold-pad that the port's maple
 * driver (port/m1/maple.c) merges into every controller condition reply it sends. Any process can
 * write them; this tool sets and reads them by hand, and a head-tracker or VR bridge would do the
 * same. The feed counts only once its magic 0x564f5044 ('VOLD') is set: this tool does it on its
 * first write, so an empty file changes nothing until something presses a button. Player 1 is
 * port 'a', player 2 is port 'b' (the same letter as M1_PADS uses for the buttons).
 *
 * Build (Linux):  zig cc -O2 tools/vold_inject.c -o sc-m1/vold-inject
 *                 (build.py builds it into the player folder and a release too)
 *
 *   vold-inject show                    # the feed as it stands now
 *   vold-inject clear                   # buttons and sticks back to nothing (-p for one port)
 *   vold-inject set 0x04                # OR button bits on: hex like M1_PADS letters
 *   vold-inject keys a,rb               # the same by name: b a s(start) u d l r y x L R (triggers)
 *   vold-inject stick -60 80             # analog offsets in -127..127; replaces, not adds
 * Buttons and sticks touch one port with -p 0|1|a|b, or both by default. -d SECONDS waits first, so
 * a run can inject at a known time. Bits accumulate (set a; set rb -> a+rb) until cleared; the
 * sticks are written as they are given. A feed left behind keeps its bits across runs (clear). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>

struct pad_feed { uint32_t magic; uint16_t btn[2]; int8_t ax[2], ay[2]; uint32_t seq; };
#define FEED_PATH "/dev/shm/vold-pad"
#define VOLD_MAGIC 0x564f5044u

static struct pad_feed *feed_open(void)
{
	int fd = open(FEED_PATH, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
	if (fd < 0 || ftruncate(fd, sizeof(struct pad_feed)) < 0)
	{
		perror(FEED_PATH);
		return NULL;
	}
	void *m = mmap(NULL, sizeof(struct pad_feed), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	close(fd);
	if (m == MAP_FAILED)
	{
		perror("mmap " FEED_PATH);
		return NULL;
	}
	return m;
}

/* the letters M1_PADS uses, plus names for them (start, up, ...); triggers are L and R */
static int button_bit(const char *s)
{
	if (!strcmp(s, "b")) return 0x0002;
	if (!strcmp(s, "a")) return 0x0004;
	if (!strcmp(s, "s") || !strcmp(s, "start")) return 0x0008;
	if (!strcmp(s, "u") || !strcmp(s, "up")) return 0x0010;
	if (!strcmp(s, "d") || !strcmp(s, "down")) return 0x0020;
	if (!strcmp(s, "l") || !strcmp(s, "left")) return 0x0040;
	if (!strcmp(s, "r") || !strcmp(s, "right")) return 0x0080;
	if (!strcmp(s, "y")) return 0x0200;
	if (!strcmp(s, "x")) return 0x0400;
	if (!strcmp(s, "L") || !strcmp(s, "lb")) return 0x1000;	/* triggers */
	if (!strcmp(s, "R") || !strcmp(s, "rb")) return 0x2000;
	return -1;
}

static int port_of(char *s)	/* a b or 0 1: the port of a command, -1 = both */
{
	if (*s == '0' || *s == 'a') return 0;
	if (*s == '1' || *s == 'b') return 1;
	return -1;
}

static int show(const struct pad_feed *f)
{
	printf("feed at " FEED_PATH ": magic %08x%s, seq %u\n", f->magic,
		f->magic == VOLD_MAGIC ? "" : " (not set: the port does not take the feed yet)", f->seq);
	for (int p = 0; p < 2; p++)
		printf(" port %c: buttons %03x   stick %+d,%+d\n", "ab"[p], f->btn[p], f->ax[p], f->ay[p]);
	return f->magic == VOLD_MAGIC;
}

int main(int argc, char **argv)
{
	if (argc < 2)
	{
		printf("usage: %s show|clear|set HEX|keys NAMES|stick X Y [-p 0|1|a|b] [-d SECONDS]\n"
			"buttons: b a s(start) u d l r y x L R (triggers), letters or hex; e.g. keys a,rb or set 0x24\n", argv[0]);
		return 1;
	}
	int port = -1, delay = -1;
	char **rest = malloc(argc * sizeof(char *));	/* the words that are not flags */
	int nrest = 0;
	for (int i = 1; i < argc; i++)
	{
		if (!strcmp(argv[i], "-p"))
			port = port_of(argv[++i]);
		else if (!strcmp(argv[i], "-d"))
			delay = atoi(argv[++i]);
		else
			rest[nrest++] = argv[i];
	}
	char **cmd = rest;
	const char *name = nrest ? *cmd++ : NULL;
	if (!name)
	{
		printf("%s: give a command (show, clear, set, keys or stick)\n", argv[0]);
		return 1;
	}
	while (delay-- > 0)
		sleep(1);
	struct pad_feed *f = feed_open();
	if (!f)
		return 1;
	if (!strcmp(name, "show"))
		return show(f) ? 0 : 1;
	if (!f->magic)
		f->magic = VOLD_MAGIC;	/* the first write: the port starts taking the feed */
	const int hi = port >= 0 ? port : 1;
	for (int p = port >= 0 ? port : 0; p <= hi; p++)
	{
		if (!strcmp(name, "clear"))
			f->btn[p] = f->ax[p] = f->ay[p] = 0;
		else if (!strcmp(name, "set") || !strcmp(name, "keys"))
		{
			char *line = strdup(cmd[0]), *save;
			for (char *s = strtok_r(line, ",", &save); s; s = strtok_r(NULL, ",", &save))
			{
				const int bit = button_bit(s);
				if (bit < 0)
				{
					const unsigned long v = strtoul(s, NULL, 0);	/* hex bits: set 0x24 */
					if (v > 0xffff)
						return printf("%s: %s is not a button or bit\n", argv[0], s), 1;
					f->btn[p] |= (uint16_t)v;
				}
				else
					f->btn[p] |= (uint16_t)bit;
			}
		}
		else if (!strcmp(name, "stick"))
		{
			const int x = atoi(cmd[0]), y = atoi(cmd[1]);
			if (x > 127 || y > 127 || x < -128 || y < -128)
				return printf("%s: stick offsets go in -127..127\n", argv[0]), 1;
			f->ax[p] = (int8_t)x, f->ay[p] = (int8_t)y;
		}
	}
	printf("feed: buttons %03x (a) / %03x (b), stick %+d,%+d / %+d,%+d (seq %u)\n",
			f->btn[0], f->btn[1], f->ax[0], f->ay[0], f->ax[1], f->ay[1], ++f->seq);
	return 0;
}
