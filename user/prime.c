#include "kernel/types.h"
#include "user/user.h"

void sieve(int left_pipe_fd) {
    int buf;
    int prime;
    if(read(left_pipe_fd,&buf,4) != 4){
        write(1,"The end",7);
        return;
    } else {
        prime = buf;
        printf("prime: %d\n",buf);
    }
    int right_pipe[2];
    pipe(right_pipe);
    int pid = fork();
    if(pid == 0){
        close (right_pipe[1]);
        close(left_pipe_fd);
        sieve(right_pipe[0]);
        exit(0);
    } else {
        close(right_pipe[0]);
        while (read(left_pipe_fd,&buf,4) > 0){
            if(buf % prime != 0) write(right_pipe[1],&buf,4);
        }
        close(left_pipe_fd);
        // this is a trick of order.
        close(right_pipe[1]);
        wait((int*)(0));
        exit(0);
    }
}

int main () {
    int fds[2];
    pipe(fds);
    int pid = fork();
    if(pid == 0){
        close(fds[1]);
        sieve(fds[0]);
        exit(0);
    } else {
        close(fds[0]);
        for (int i = 2;i <= 280;i++) {
            write(fds[1],&i,4);
        }
        close(fds[1]);
        wait((int*)(0));
    }
    exit(0);
}