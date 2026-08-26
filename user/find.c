#include "kernel/types.h"
#include "user/user.h"
#include "kernel/fs.h"
#include "kernel/stat.h"


void find(char* path,char* target){
    int fd;
    struct dirent de;
    struct stat st;
    char buf[100];

    if((fd = open(path, 0)) < 0) {
        fprintf(2,"find : can not open file %s\n",path);
        return;
    }

    if(fstat(fd,&st) < 0) {
        fprintf(2,"find : cannot get stat : %s\n",path);
        close(fd);
        return;
    }

    if(st.type != T_DIR) {
        // Find the LAST '/' to extract the filename
        char *filename = path + strlen(path);
        while(filename > path && *filename != '/')
            filename--;
        if(*filename == '/')
            filename++;
        if(strcmp(filename,target) == 0) {
            printf("%s\n",path);
        }
        close(fd);
        return;
    }

    char *p;
    strcpy(buf,path);
    p = buf + strlen(buf);
    *p++ = '/';

    // while the directory is originally a file, which contains a bunch of dirent.
    while(read(fd,&de,sizeof(de)) == sizeof(de)) {
        if(de.inum == 0) continue;
        if(strcmp(de.name,".") == 0 || strcmp(de.name,"..") == 0) continue;

        memmove(p,de.name,strlen(de.name));
        p[strlen(de.name)] = 0;
        find(buf,target);
    }
    close(fd);
}

// the impl of find
int main (int argc,char* argv[]) {
    if(argc == 2) {
        find(".", argv[1]);
    } else if (argc == 3) {
        find(argv[1], argv[2]);
    } else {
        fprintf(2,"Usage: find [path] target\n");
        exit(1);
    }
    exit(0);
}