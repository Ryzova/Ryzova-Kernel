/* SPDX-License-Identifier: GPL-3.0-only */
enum { Columns=72, Rows=20, KeyEvent=1<<24, ResizeEvent=6<<24 };
int pointerevent(int,int,int);
int vtinput(int (*)(void),int,int);
