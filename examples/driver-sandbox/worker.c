/* SPDX-License-Identifier: GPL-3.0-only */
/* Trusted launcher and framing for the Linux x86-64 fixture lab. */
#define _GNU_SOURCE
#include <stddef.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <string.h>
#include "worker.h"

#if !defined(__x86_64__) || defined(__ILP32__)
#error "This fixture runner requires the Linux x86-64 syscall ABI"
#endif

static int
restrict_worker(void)
{
	const struct rlimit core = {0, 0}, cpu = {3, 3};
	const struct rlimit memory = {32 * 1024 * 1024, 32 * 1024 * 1024};
	struct sock_filter rules[] = {
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_exit_group, 6, 0),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_exit, 5, 0),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_read, 1, 0),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_write, 0, 2),
		/* Only the broker socket (fd 0) may be read or written. */
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0])),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0, 1, 0),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
	};
	struct sock_fprog program = {sizeof rules / sizeof rules[0], rules};

	return close_range(1, ~0U, 0) == 0 &&
	       setrlimit(RLIMIT_CORE, &core) == 0 &&
	       setrlimit(RLIMIT_CPU, &cpu) == 0 &&
	       setrlimit(RLIMIT_AS, &memory) == 0 &&
	       prctl(PR_SET_DUMPABLE, 0, 0, 0, 0) == 0 &&
	       prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0 &&
	       prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) == 0;
}

int
main(int argc, char **argv)
{
	unsigned char in[Tag + MaxReport + 1], out[Tag + 1 + Fields];
	unsigned profile;
	ssize_t n;

	if(argc != 2 || (strcmp(argv[1], "1") && strcmp(argv[1], "2")))
		return 2;
	profile = argv[1][0] - '0';
	if(!restrict_worker())
		return 3;
	if(write(0, "ready", 5) != 5)
		_exit(4);
	for(;;){
		/* One extra byte makes oversized seqpacket records detectable. */
		n = read(0, in, sizeof in);
		if(n == 0)
			_exit(0);
		if(n <= Tag || n > Tag + MaxReport)
			_exit(5);
		memcpy(out, in, Tag);
		out[Tag] = profile;
		if(!decode(profile, in + Tag, (size_t)n - Tag, out + Tag + 1))
			_exit(6);
		if(write(0, out, sizeof out) != sizeof out)
			_exit(7);
	}
}
