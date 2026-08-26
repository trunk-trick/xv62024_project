#include "kernel/types.h"
#include "user/user.h"

int main () {
    int fd_1[2];
    int fd_2[2];
    char buf[100];
    pipe(fd_1);
    pipe(fd_2);
    int pid = fork();
    if(pid == 0){
        close(fd_1[1]);
        close(fd_2[0]);
        buf[0] = 'p';
        if(read(fd_1[0],buf,100) == 1) {
            printf("%d: receive ping\n",getpid());
        }
        write(fd_2[1],buf,1);
        close(fd_1[0]);
        close(fd_2[1]);
    } else {
        close(fd_2[1]);
        close(fd_1[0]);
        buf[0] = 'o';
        write(fd_1[1],buf,1);
        if(read(fd_2[0],buf,100) == 1){
            printf("%d: receive pong\n",getpid());
        }
        wait((int *)(0));
        close(fd_1[1]);
        close(fd_2[0]);
    }
    exit(0);
}