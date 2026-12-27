# Winsock (WS2.dll) on the IHU, for engine/net_wince.c. SensusWeather uses most of these on a car;
# setsockopt, sendto and recvfrom have not been used on one yet. If the app does not start, look there first.
# Only builtin C types are used so the generated header needs no prelude.
@dll WS2.dll
int WSAStartup(unsigned short ver, void *data);
int WSAGetLastError(void);
unsigned int socket(int af, int type, int proto);
int bind(unsigned int s, const void *addr, int len);
int closesocket(unsigned int s);
int ioctlsocket(unsigned int s, long cmd, unsigned long *arg);
int setsockopt(unsigned int s, int level, int name, const char *val, int len);
int sendto(unsigned int s, const char *buf, int len, int flags, const void *to, int tolen);
int recvfrom(unsigned int s, char *buf, int len, int flags, void *from, int *fromlen);
void *gethostbyname(const char *name);
