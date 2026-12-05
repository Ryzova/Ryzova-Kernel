#include <assert.h>
#include "../sys/src/cmd/ryzline/editline.h"
int main(void){
	Editline l = {0};
	assert(editinsert(&l,'a') && editinsert(&l,' ') && editinsert(&l,0xd9a));
	editmove(&l,-1,1);
	assert(l.cursor == 2);
	editdelete(&l,0);
	editdelete(&l,1);
	assert(l.length == 1 && l.cursor == 1 && l.rune[0] == 'a');
	assert(!editinsert(&l,'\n') && !editinsert(&l,0xd800));
	while(l.length < 1024) assert(editinsert(&l,0x1f680));
	assert(!editinsert(&l,'x'));
	return 0;
}
