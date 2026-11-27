#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define PORT 5050
#define LINE 2048
#define NAME 32
#define GROUP 48
#define TEXT 1500

typedef struct Client { int fd; char name[NAME]; struct Client *next; } Client;
typedef struct User { char name[NAME]; Client *client; struct User *left,*right; } User;
typedef struct Member { char name[NAME]; struct Member *next; } Member;
typedef struct Group { char name[GROUP]; Member *members; struct Group *next; } Group;
typedef struct Message { char kind; char room[NAME*2+2], sender[NAME], stamp[32], text[TEXT]; struct Message *next; } Message;

static Client *clients;
static User *users;
static Group *groups;
static Message *mh, *mt;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static int sendall(int fd,const char *s,size_t n) {
    size_t p=0; while(p<n) { ssize_t k=send(fd,s+p,n-p,0); if(k<0&&errno==EINTR)continue; if(k<=0)return -1; p+=(size_t)k; } return 0;
}
static void say(int fd,const char *fmt,...) {
    char b[LINE+128]; va_list ap; va_start(ap,fmt); vsnprintf(b,sizeof(b)-2,fmt,ap); va_end(ap);
    strcat(b,"\n"); sendall(fd,b,strlen(b));
}
static int valid(const char *s,size_t max) {
    if(!s||!*s||strlen(s)>=max)return 0;
    for(;*s;s++) if(!((*s>='a'&&*s<='z')||(*s>='A'&&*s<='Z')||(*s>='0'&&*s<='9')||*s=='_'||*s=='-'))return 0;
    return 1;
}
static User *find_user(User *r,const char *n) {
    while(r){int c=strcmp(n,r->name);if(!c)return r;r=c<0?r->left:r->right;}return NULL;
}
static User *insert_user(User *r,Client *c) {
    if(!r){User *u=calloc(1,sizeof(*u));if(u){strcpy(u->name,c->name);u->client=c;}return u;}
    int x=strcmp(c->name,r->name);if(x<0)r->left=insert_user(r->left,c);else if(x>0)r->right=insert_user(r->right,c);return r;
}
static User *min_user(User *r){while(r&&r->left)r=r->left;return r;}
static User *delete_user(User *r,const char *n) {
    if(!r)return NULL;int x=strcmp(n,r->name);
    if(x<0)r->left=delete_user(r->left,n);else if(x>0)r->right=delete_user(r->right,n);
    else {if(!r->left){User *q=r->right;free(r);return q;}if(!r->right){User *q=r->left;free(r);return q;}
        User *q=min_user(r->right);strcpy(r->name,q->name);r->client=q->client;r->right=delete_user(r->right,q->name);}
    return r;
}
static Group *find_group(const char *n){for(Group*g=groups;g;g=g->next)if(!strcmp(g->name,n))return g;return NULL;}
static int member(Group*g,const char*n){for(Member*m=g?g->members:NULL;m;m=m->next)if(!strcmp(m->name,n))return 1;return 0;}
static int add_member(Group*g,const char*n){if(member(g,n))return 1;Member*m=calloc(1,sizeof(*m));if(!m)return 0;strcpy(m->name,n);m->next=g->members;g->members=m;return 1;}
static void stamp(char*out){time_t t=time(NULL);struct tm x;localtime_r(&t,&x);strftime(out,32,"%F %T",&x);}
static void save_message(char k,const char*r,const char*s,const char*t){
    Message*m=calloc(1,sizeof(*m));if(!m)return;m->kind=k;snprintf(m->room,sizeof(m->room),"%s",r);snprintf(m->sender,sizeof(m->sender),"%s",s);snprintf(m->text,sizeof(m->text),"%s",t);stamp(m->stamp);
    if(mt)mt->next=m;else mh=m;mt=m;
    FILE*f=fopen("messages.log","a");if(f){fprintf(f,"%c\t%s\t%s\t%s\t%s\n",k,r,s,m->stamp,t);fclose(f);}
}
static void load_data(void){
    FILE*f=fopen("groups.db","r");char line[512];
    if(f){while(fgets(line,sizeof(line),f)){line[strcspn(line,"\r\n")]=0;char*bar=strchr(line,'|');if(!bar)continue;*bar++=0;if(!valid(line,GROUP))continue;Group*g=calloc(1,sizeof(*g));if(!g)break;strcpy(g->name,line);char*save=NULL;for(char*u=strtok_r(bar,",",&save);u;u=strtok_r(NULL,",",&save))if(valid(u,NAME))add_member(g,u);g->next=groups;groups=g;}fclose(f);}
    f=fopen("messages.log","r");
    if(f){while(fgets(line,sizeof(line),f)){char*sv=NULL,*k=strtok_r(line,"\t",&sv),*r=strtok_r(NULL,"\t",&sv),*s=strtok_r(NULL,"\t",&sv),*ts=strtok_r(NULL,"\t",&sv),*tx=strtok_r(NULL,"\n",&sv);if(!k||!r||!s||!ts||!tx)continue;Message*m=calloc(1,sizeof(*m));if(!m)break;m->kind=k[0];snprintf(m->room,sizeof(m->room),"%s",r);snprintf(m->sender,sizeof(m->sender),"%s",s);snprintf(m->stamp,sizeof(m->stamp),"%s",ts);snprintf(m->text,sizeof(m->text),"%s",tx);if(mt)mt->next=m;else mh=m;mt=m;}fclose(f);}
}
static void save_groups(void){FILE*f=fopen("groups.db","w");if(!f)return;for(Group*g=groups;g;g=g->next){fprintf(f,"%s|",g->name);int first=1;for(Member*m=g->members;m;m=m->next){fprintf(f,"%s%s",first?"":",",m->name);first=0;}fputc('\n',f);}fclose(f);}
static void clean(char*s){for(;*s;s++)if(*s=='\t'||*s=='\r'||*s=='\n')*s=' ';}
static void room_private(const char*a,const char*b,char*out){if(strcmp(a,b)<0)snprintf(out,NAME*2+2,"%s:%s",a,b);else snprintf(out,NAME*2+2,"%s:%s",b,a);}
static void command(Client*c,char*line){
    char*save=NULL,*cmd=strtok_r(line," ",&save);if(!cmd)return;
    if(!strcmp(cmd,"/help"))say(c->fd,"/users | /groups | /msg USER message | /group-create GROUP | /group-add GROUP USER | /gmsg GROUP message | /history USER | /ghistory GROUP | /quit");
    else if(!strcmp(cmd,"/users")){pthread_mutex_lock(&lock);char b[LINE]="ONLINE:";for(Client*x=clients;x;x=x->next){if(strlen(b)+strlen(x->name)+2>=sizeof(b))break;strcat(b," ");strcat(b,x->name);}say(c->fd,"%s",b);pthread_mutex_unlock(&lock);}
    else if(!strcmp(cmd,"/groups")){pthread_mutex_lock(&lock);char b[LINE]="GROUPS:";for(Group*g=groups;g;g=g->next)if(member(g,c->name)){strcat(b," ");strcat(b,g->name);}say(c->fd,"%s",b);pthread_mutex_unlock(&lock);}
    else if(!strcmp(cmd,"/msg")){
        char*to=strtok_r(NULL," ",&save),*tx=save;if(tx)while(*tx==' ')tx++;
        if(!to||!tx||!*tx||!valid(to,NAME)){say(c->fd,"Usage: /msg USER message");return;}clean(tx);
        char room[NAME*2+2];room_private(c->name,to,room);pthread_mutex_lock(&lock);User*u=find_user(users,to);
        if(!u||!u->client)say(c->fd,"ERROR: User is offline.");else{save_message('P',room,c->name,tx);say(u->client->fd,"[PRIVATE from %s] %s",c->name,tx);say(c->fd,"[PRIVATE to %s] %s",to,tx);}pthread_mutex_unlock(&lock);
    } else if(!strcmp(cmd,"/group-create")){
        char*n=strtok_r(NULL," ",&save);if(!n||!valid(n,GROUP)){say(c->fd,"Usage: /group-create GROUP (letters, digits, _ or -)");return;}
        pthread_mutex_lock(&lock);if(find_group(n))say(c->fd,"ERROR: Group exists.");else{Group*g=calloc(1,sizeof(*g));if(!g)say(c->fd,"ERROR: Memory allocation failed.");else{strcpy(g->name,n);add_member(g,c->name);g->next=groups;groups=g;save_groups();say(c->fd,"OK: Group %s created.",n);}}pthread_mutex_unlock(&lock);
    } else if(!strcmp(cmd,"/group-add")){
        char*gname=strtok_r(NULL," ",&save),*un=strtok_r(NULL," ",&save);if(!gname||!un||!valid(un,NAME)){say(c->fd,"Usage: /group-add GROUP USER");return;}
        pthread_mutex_lock(&lock);Group*g=find_group(gname);User*u=find_user(users,un);
        if(!g||!member(g,c->name))say(c->fd,"ERROR: Group missing or you are not a member.");
        else if(!u)say(c->fd,"ERROR: User must be online to invite in this version.");
        else if(add_member(g,un)){save_groups();say(u->client->fd,"NOTICE: Added to group %s.",gname);say(c->fd,"OK: %s added to %s.",un,gname);}else say(c->fd,"ERROR: Could not add member.");
        pthread_mutex_unlock(&lock);
    } else if(!strcmp(cmd,"/gmsg")){
        char*gn=strtok_r(NULL," ",&save),*tx=save;if(tx)while(*tx==' ')tx++;if(!gn||!tx||!*tx){say(c->fd,"Usage: /gmsg GROUP message");return;}clean(tx);
        pthread_mutex_lock(&lock);Group*g=find_group(gn);if(!g||!member(g,c->name))say(c->fd,"ERROR: Group missing or you are not a member.");else{save_message('G',gn,c->name,tx);for(Member*m=g->members;m;m=m->next){User*u=find_user(users,m->name);if(u&&u->client)say(u->client->fd,"[GROUP %s | %s] %s",gn,c->name,tx);}}pthread_mutex_unlock(&lock);
    } else if(!strcmp(cmd,"/history")||!strcmp(cmd,"/ghistory")){
        int gr=!strcmp(cmd,"/ghistory");char*a=strtok_r(NULL," ",&save);if(!a){say(c->fd,"Provide a username/group.");return;}
        pthread_mutex_lock(&lock);char room[NAME*2+2];if(gr){Group*g=find_group(a);if(!g||!member(g,c->name)){say(c->fd,"ERROR: Not a group member.");pthread_mutex_unlock(&lock);return;}snprintf(room,sizeof(room),"%s",a);}else room_private(c->name,a,room);
        say(c->fd,"HISTORY START");int count=0;for(Message*m=mh;m;m=m->next)if(m->kind==(gr?'G':'P')&&!strcmp(m->room,room)){say(c->fd,"[%s] %s: %s",m->stamp,m->sender,m->text);count++;}say(c->fd,"HISTORY END: %d messages",count);pthread_mutex_unlock(&lock);
    } else if(!strcmp(cmd,"/quit")){say(c->fd,"BYE");shutdown(c->fd,SHUT_RDWR);}
    else say(c->fd,"Unknown command. Type /help.");
}
static void*client_main(void*arg){
    Client*c=arg;char buf[LINE];ssize_t n=recv(c->fd,buf,sizeof(buf)-1,0);if(n<=0)goto out;buf[n]=0;buf[strcspn(buf,"\r\n")]=0;char*name=buf;if(!strncmp(name,"LOGIN ",6))name+=6;
    if(!valid(name,NAME)){say(c->fd,"ERROR: Invalid username. Use letters, digits, _ or -.");goto out;}strcpy(c->name,name);
    pthread_mutex_lock(&lock);if(find_user(users,c->name)){pthread_mutex_unlock(&lock);say(c->fd,"ERROR: Username already online.");goto out;}c->next=clients;clients=c;users=insert_user(users,c);pthread_mutex_unlock(&lock);
    say(c->fd,"WELCOME %s. Type /help.",c->name);
    while((n=recv(c->fd,buf,sizeof(buf)-1,0))>0){buf[n]=0;char*p=buf;while(*p){char*e=strchr(p,'\n');if(e)*e=0;p[strcspn(p,"\r")]=0;if(*p)command(c,p);if(!e)break;p=e+1;}}
out:
    pthread_mutex_lock(&lock);if(c->name[0]){Client**p=&clients;while(*p&&*p!=c)p=&(*p)->next;if(*p)*p=c->next;users=delete_user(users,c->name);}pthread_mutex_unlock(&lock);close(c->fd);free(c);return NULL;
}
int main(int argc,char**argv){
    int port=argc>1?atoi(argv[1]):PORT;if(port<1||port>65535){fprintf(stderr,"Invalid port\n");return 1;}
    signal(SIGPIPE,SIG_IGN);load_data();int s=socket(AF_INET,SOCK_STREAM,0);if(s<0){perror("socket");return 1;}int yes=1;setsockopt(s,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof(yes));
    struct sockaddr_in a={0};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_ANY);a.sin_port=htons((unsigned short)port);
    if(bind(s,(struct sockaddr*)&a,sizeof(a))<0){perror("bind");return 1;}if(listen(s,50)<0){perror("listen");return 1;}
    printf("SmartConnect C server listening on TCP port %d\n",port);printf("Persistent files: groups.db, messages.log\n");
    for(;;){int fd=accept(s,NULL,NULL);if(fd<0){if(errno==EINTR)continue;perror("accept");continue;}Client*c=calloc(1,sizeof(*c));if(!c){close(fd);continue;}c->fd=fd;pthread_t t;if(pthread_create(&t,NULL,client_main,c)){close(fd);free(c);}else pthread_detach(t);}
}
