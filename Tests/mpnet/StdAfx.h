// Linux test shim standing in for the engine's StdAfx.h + winsock
#pragma once
#include <string>
#include <vector>
#include <list>
#include <cstring>
#include <cstdio>
#include <cerrno>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <netdb.h>
#include <arpa/inet.h>
using namespace std;
typedef unsigned int DWORD; typedef int BOOL; typedef unsigned long u_long; typedef unsigned short u_short;
#define TRUE 1
typedef int SOCKET;
#define INVALID_SOCKET (-1)
#define WSAEWOULDBLOCK EWOULDBLOCK
struct WSADATA { int x; };
inline int WSAStartup(int, WSADATA*) { return 0; }
#define MAKEWORD(a,b) 0
inline int WSAGetLastError() { return (errno==EINPROGRESS)?EWOULDBLOCK:errno; }
inline int closesocket(int s) { return close(s); }
#define FIONBIO 1
inline int ioctlsocket(int s, int, u_long*) { return fcntl(s, F_SETFL, fcntl(s,F_GETFL)|O_NONBLOCK); }
inline DWORD GetTickCount() { timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (DWORD)(t.tv_sec*1000+t.tv_nsec/1000000); }
template<class T> inline const T Min(const T a, const T b) { return a<b?a:b; }
// Winsock ignores nfds; Linux needs it
inline int select_shim(int, fd_set*r, fd_set*w, fd_set*e, timeval*tv) { return ::select(FD_SETSIZE, r, w, e, tv); }
#define select select_shim
#define send(a,b,c,d) ::send(a,b,c,(d)|MSG_NOSIGNAL)
