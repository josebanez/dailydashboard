// Font set per board. Code names fonts by their E1001 size (FONT_BOLD_15
// = the E1001's Bold 15pt); on the E1003 each maps to the 7/3-scaled
// header instead (see board.h's SCALE_NUM/SCALE_DEN and tools/README.md).
#pragma once

#include "board.h"

#if defined(BOARD_E1003)

#include <Fonts/AtkinsonHyperlegibleNext_Bold18pt7b.h>
#include <Fonts/AtkinsonHyperlegibleNext_Bold23pt7b.h>
#include <Fonts/AtkinsonHyperlegibleNext_Bold35pt7b.h>
#include <Fonts/AtkinsonHyperlegibleNext_Bold37pt7b.h>
#include <Fonts/AtkinsonHyperlegibleNext_Bold46pt7b.h>
#include <Fonts/AtkinsonHyperlegibleNext_Regular16pt7b.h>
#include <Fonts/AtkinsonHyperlegibleNext_Regular23pt7b.h>
#include <Fonts/AtkinsonHyperlegibleNext_Regular28pt7b.h>
#include <Fonts/AtkinsonHyperlegibleNext_Regular30pt7b.h>

#define FONT_BOLD_8 (&AtkinsonHyperlegibleNext_Bold18pt7b)
#define FONT_BOLD_10 (&AtkinsonHyperlegibleNext_Bold23pt7b)
#define FONT_BOLD_15 (&AtkinsonHyperlegibleNext_Bold35pt7b)
#define FONT_BOLD_16 (&AtkinsonHyperlegibleNext_Bold37pt7b)
#define FONT_BOLD_20 (&AtkinsonHyperlegibleNext_Bold46pt7b)
#define FONT_REGULAR_7 (&AtkinsonHyperlegibleNext_Regular16pt7b)
#define FONT_REGULAR_10 (&AtkinsonHyperlegibleNext_Regular23pt7b)
#define FONT_REGULAR_12 (&AtkinsonHyperlegibleNext_Regular28pt7b)
#define FONT_REGULAR_13 (&AtkinsonHyperlegibleNext_Regular30pt7b)

#else

#include <Fonts/AtkinsonHyperlegibleNext_Bold10pt7b.h>
#include <Fonts/AtkinsonHyperlegibleNext_Bold15pt7b.h>
#include <Fonts/AtkinsonHyperlegibleNext_Bold16pt7b.h>
#include <Fonts/AtkinsonHyperlegibleNext_Bold20pt7b.h>
#include <Fonts/AtkinsonHyperlegibleNext_Bold8pt7b.h>
#include <Fonts/AtkinsonHyperlegibleNext_Regular10pt7b.h>
#include <Fonts/AtkinsonHyperlegibleNext_Regular12pt7b.h>
#include <Fonts/AtkinsonHyperlegibleNext_Regular13pt7b.h>
#include <Fonts/AtkinsonHyperlegibleNext_Regular7pt7b.h>

#define FONT_BOLD_8 (&AtkinsonHyperlegibleNext_Bold8pt7b)
#define FONT_BOLD_10 (&AtkinsonHyperlegibleNext_Bold10pt7b)
#define FONT_BOLD_15 (&AtkinsonHyperlegibleNext_Bold15pt7b)
#define FONT_BOLD_16 (&AtkinsonHyperlegibleNext_Bold16pt7b)
#define FONT_BOLD_20 (&AtkinsonHyperlegibleNext_Bold20pt7b)
#define FONT_REGULAR_7 (&AtkinsonHyperlegibleNext_Regular7pt7b)
#define FONT_REGULAR_10 (&AtkinsonHyperlegibleNext_Regular10pt7b)
#define FONT_REGULAR_12 (&AtkinsonHyperlegibleNext_Regular12pt7b)
#define FONT_REGULAR_13 (&AtkinsonHyperlegibleNext_Regular13pt7b)

#endif
