#include "kernel/types.h"
#include "user/user.h"

int main (int argc,char* argv[]) {
    char* cmd_argv[32];
    char buf[500];
    int i,pid;
    // argv[0] is for xarg.
    for (i = 1;i < argc;i++) {
        cmd_argv[i - 1] = argv[i];
    }

    while(gets(buf,sizeof(buf)) != 0) {
        if(buf[0] == 0) break;
        buf[strlen(buf) - 1] = 0;
        cmd_argv[i - 1] = buf;
        cmd_argv[i] = 0;

        pid = fork();
        if(pid == 0) {
            exec(cmd_argv[0],cmd_argv);
        } else {
            wait((int *)(0));
        }
    }
    exit(0);
}
