#define _POSIX_C_SOURCE 200809L
#include <netdb.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#define LINE 2048
static int fd;
static volatile int running=1;
static void*receive_messages(void*x){(void)x;char b[LINE];while(running){ssize_t n=recv(fd,b,sizeof(b)-1,0);if(n<=0)break;b[n]=0;fputs(b,stdout);fflush(stdout);}running=0;return NULL;}
static int send_line(const char*s){char b[LINE+2];snprintf(b,sizeof(b),"%s\n",s);size_t len=strlen(b),p=0;while(p<len){ssize_t n=send(fd,b+p,len-p,0);if(n<=0)return -1;p+=(size_t)n;}return 0;}
int main(int argc,char**argv){
    if(argc<3||argc>4){fprintf(stderr,"Usage: %s SERVER_IP PORT [USERNAME]\n",argv[0]);return 1;}
    int port=atoi(argv[2]);char name[32];if(argc==4)snprintf(name,sizeof(name),"%s",argv[3]);else{printf("Username: ");if(!fgets(name,sizeof(name),stdin))return 1;name[strcspn(name,"\r\n")]=0;}
    char ps[16];snprintf(ps,sizeof(ps),"%d",port);struct addrinfo h={0},*r=NULL;h.ai_family=AF_INET;h.ai_socktype=SOCK_STREAM;
    int e=getaddrinfo(argv[1],ps,&h,&r);if(e){fprintf(stderr,"Address error: %s\n",gai_strerror(e));return 1;}
    fd=socket(r->ai_family,r->ai_socktype,r->ai_protocol);if(fd<0||connect(fd,r->ai_addr,r->ai_addrlen)<0){perror("connect");freeaddrinfo(r);return 1;}freeaddrinfo(r);
    char login[64];snprintf(login,sizeof(login),"LOGIN %s",name);if(send_line(login)<0){perror("send");return 1;}
    pthread_t t;pthread_create(&t,NULL,receive_messages,NULL);
    printf("Connected. Type /help for commands.\n");
    char line[LINE];while(running&&fgets(line,sizeof(line),stdin)){line[strcspn(line,"\r\n")]=0;if(!*line)continue;if(send_line(line)<0)break;if(!strcmp(line,"/quit"))break;}
    running=0;shutdown(fd,SHUT_RDWR);close(fd);pthread_join(t,NULL);return 0;
}
