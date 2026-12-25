# Winsock (WS2.dll) on the IHU, for Doom's UDP netplay (net_wince.c).
# The unit is known to export the TCP set (see SensusWeather's ws2.spec, car-tested);
# sendto/recvfrom are standard WS2.dll exports but are first exercised here, so if the
# app fails to load with an unresolved import, that is the name to check.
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
