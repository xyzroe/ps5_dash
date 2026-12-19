#include <sys/socket.h>
#define WEB_PORT 8765
int start(void){ int s=socket(2,1,0); struct sockaddr_in a; a.sin_port=htons(WEB_PORT); bind(s,(void*)&a,sizeof a); listen(s,8); return s; }
