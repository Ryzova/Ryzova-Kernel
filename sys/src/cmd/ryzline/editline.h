/* SPDX-License-Identifier: GPL-3.0-only */
typedef struct Editline Editline;
struct Editline {
	int rune[1024];
	int length;
	int cursor;
};

/* The caller supplies decoded Unicode scalar values. */
static int
editinsert(Editline *line, int rune)
{
	int i;

	if(line->length == 1024 || rune < 32 || (rune >= 127 && rune <= 159)
	|| (rune >= 0xd800 && rune <= 0xdfff) || rune > 0x10ffff)
		return 0;
	for(i = line->length; i > line->cursor; i--)
		line->rune[i] = line->rune[i-1];
	line->rune[line->cursor++] = rune;
	line->length++;
	return 1;
}

static void
editdelete(Editline *line, int backward)
{
	int i;

	if(backward){
		if(line->cursor == 0)
			return;
		line->cursor--;
	}
	if(line->cursor == line->length)
		return;
	for(i = line->cursor; i+1 < line->length; i++)
		line->rune[i] = line->rune[i+1];
	line->length--;
}

static void
editmove(Editline *line, int direction, int word)
{
	int p;

	p = line->cursor;
	if(direction < 0 && word){
		while(p > 0 && line->rune[p-1] == ' ') p--;
		while(p > 0 && line->rune[p-1] != ' ') p--;
	}else if(direction > 0 && word){
		while(p < line->length && line->rune[p] != ' ') p++;
		while(p < line->length && line->rune[p] == ' ') p++;
	}else if(direction < 0 && p > 0)
		p--;
	else if(direction > 0 && p < line->length)
		p++;
	line->cursor = p;
}
