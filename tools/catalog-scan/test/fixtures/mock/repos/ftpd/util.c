#include "ftp.h"
static const int ftp_port = 2121; /* ftp control */
int serve(){ return listen(0, 1); }
