/* SPDX-License-Identifier: GPL-3.0-only */
/* Volatile, unlinked guest files. Names are diagnostic labels only. Slot
 * reuse follows the existing description, mapping and futex references. */
static int64_t
memfd_create_guest(RyzLinuxProcess *p,const RyzLinuxRegs *r)
{
    unsigned int i,id,fd;
    int slot;
    unsigned char *ch;
    RyzVnode *node;
    RyzLinuxFD *f;
    if(r->rsi&~UINT64_C(3))return -22;
    /* Linux reserves six bytes of NAME_MAX for "memfd:". Do not read
     * past the first NUL, including at the end of a readable page. */
    for(i=0;i<=249;i++){
        if(r->rdi>UINT64_MAX-i || !buffer(p,r->rdi+i,1,0,&ch))return -14;
        if(!*ch)break;
    }
    if(i>249)return -22;
    for(fd=0;fd<p->file_limit;fd++)if(!p->fds[fd].open)break;
    if(fd==p->file_limit)return -24;
    slot=vfs_slot(p->world);
    if(slot<0)return slot;
    if(p->world->next_inode==UINT64_MAX)return -28;
    id=new_description(p);
    if(!id)return -24;

    node=&p->world->nodes[slot];
    memset(node,0,sizeof *node);
    node->used=node->memfd=1;
    node->inode=p->world->next_inode++;
    node->permissions=0600;
    node->seals=(r->rsi&2)?0:RYZ_SEAL_SEAL;
    vfs_stamp(p,node,1);
    node->atime=node->mtime;
    node->atime_ns=node->mtime_ns;
    f=&p->fds[fd];
    memset(f,0,sizeof *f);
    f->open=1;
    f->mode=2;
    f->cloexec=(int)(r->rsi&1);
    f->description=id;
    f->node=RYZ_NS_VFS;
    f->vnode=(unsigned int)slot;
    return fd;
}

/* The seal set is shared by all aliases. A failed addition sets no bits.
 * A shared mapping that can regain write access also blocks F_SEAL_WRITE. */
static int64_t
memfd_seal(RyzLinuxProcess *p,const RyzLinuxRegs *r)
{
    RyzLinuxFD *f;
    RyzVnode *node;
    if(r->rdi>=RYZ_LINUX_FD_MAX || !p->fds[r->rdi].open)return -9;
    f=&p->fds[r->rdi];
    if(f->node!=RYZ_NS_VFS)return -22;
    node=RYZ_VFS_NODE(p->world,f->vnode);
    if(!node->memfd)return -22;
    if(r->rsi==1034)return node->seals;
    if(r->rdx&~UINT64_C(31))return -22;
    if(!f->mode || (node->seals&RYZ_SEAL_SEAL))return -1;
    if((r->rdx&RYZ_SEAL_WRITE) && node->write_maps)return -16;
    node->seals|=(unsigned int)r->rdx;
    return 0;
}
