/* Display: the firmware GS text console (80x25, ARC control sequences), NT blue screen colours
 * (bright white on blue). Text also goes to the EE SIO as "CON| " lines (firmware echo). */
#include "halp.h"

static BOOLEAN HalpDisplayOwned;
static BOOLEAN HalpDisplayReady;
static PHAL_RESET_DISPLAY_PARAMETERS HalpResetDisplay;

static VOID HalpConString(const char *s)
{
	ULONG n = 0;
	while (s[n])
		n++;
	HalpConWrite(s, n);
}

/* Takes the display back from a video driver: its reset routine (videoprt calls the
 * miniport's HwResetHw), then the firmware text console (frame buffer upload off).
 * CSI = 0x9b; 44 blue background, 37;1 bright white, 2J clear and home */
VOID HalpInitializeDisplay(VOID)
{
	ULONG s;
	if (!HalpDisplayOwned && HalpResetDisplay)
		HalpResetDisplay(80, 25);
	s = HalpDisableInterrupts();
	HalpFbConsole();
	HalpConString("\x9b" "0m\x9b" "44m\x9b" "37;1m\x9b" "2J");
	HalpDisplayReady = TRUE;
	HalpDisplayOwned = TRUE;
	HalpRestoreInterrupts(s);
}

VOID HalDisplayString(PUCHAR String)
{
	static char buf[160];
	ULONG s, n = 0, i;
	HT(HalDisplayString);
	if (!HalpDisplayReady || !HalpDisplayOwned)
		HalpInitializeDisplay();
	s = HalpDisableInterrupts();
	for (i = 0; String[i]; i++) {
		if (n + 2 >= sizeof(buf)) {
			HalpConWrite(buf, n);
			n = 0;
		}
		if (String[i] == '\n')
			buf[n++] = '\r';
		buf[n++] = (char)String[i];
	}
	if (n)
		HalpConWrite(buf, n);
	HalpRestoreInterrupts(s);
}

VOID HalAcquireDisplayOwnership(PHAL_RESET_DISPLAY_PARAMETERS ResetDisplayParameters)
{
	HT(HalAcquireDisplayOwnership);
	HalpResetDisplay = ResetDisplayParameters;
	HalpDisplayOwned = FALSE;
}

struct arc_display_status {
	USHORT x, y, max_x, max_y;
	UCHAR fg, bg, high, uline, reverse;
};

VOID HalQueryDisplayParameters(PULONG WidthInCharacters, PULONG HeightInLines, PULONG CursorColumn,
			       PULONG CursorRow)
{
	const struct arc_display_status *st;
	ULONG s;
	HT(HalQueryDisplayParameters);
	s = HalpDisableInterrupts();
	st = (const struct arc_display_status *)HalpArc(36, 1, 0, 0, 0);
	*WidthInCharacters = st ? st->max_x : 80;
	*HeightInLines = st ? st->max_y : 25;
	*CursorColumn = st ? st->x - 1u : 0;
	*CursorRow = st ? st->y - 1u : 0;
	HalpRestoreInterrupts(s);
}

VOID HalSetDisplayParameters(ULONG CursorColumn, ULONG CursorRow)
{
	char b[24];
	HT(HalSetDisplayParameters);
	if (CursorColumn > 79)
		CursorColumn = 79;
	if (CursorRow > 24)
		CursorRow = 24;
	{
		__builtin_va_list ap;
		(void)ap;
	}
	b[0] = (char)0x9b;
	b[1] = (char)('0' + (CursorRow + 1) / 10);
	b[2] = (char)('0' + (CursorRow + 1) % 10);
	b[3] = ';';
	b[4] = (char)('0' + (CursorColumn + 1) / 10);
	b[5] = (char)('0' + (CursorColumn + 1) % 10);
	b[6] = 'H';
	HalpConWrite(b, 7);
}
