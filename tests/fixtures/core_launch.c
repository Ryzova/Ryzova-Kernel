/* SPDX-License-Identifier: GPL-3.0-only */
/* Test-only argv oracle. Never installed or built into ryzwork. */
#define main inspector_main
#include "../../sys/src/cmd/ryzwork/ryzwork.c"
#undef main

int
main(int argc, char **argv)
{
	static CorePlan plan;
	char *err, **v;
	int i;

	err = coreprepare(&plan, argc-1, argv+1, &v);
	if(err){
		fprintf(stderr, "%s\n", err);
		return 1;
	}
	for(i=0; v[i]; i++)
		fwrite(v[i], 1, strlen(v[i])+1, stdout);
	free(v);
	return 0;
}
