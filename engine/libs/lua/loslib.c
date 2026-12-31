/*
** $Id: loslib.c $
** Standard Operating System library
** See Copyright Notice in lua.h
*/

#define loslib_c
#define LUA_LIB

#include "lprefix.h"


#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "lua.h"

#include "lauxlib.h"
#include "lualib.h"


/*
** {==================================================================
** List of valid conversion specifiers for the 'strftime' function;
** options are grouped by length; group of length 2 start with '||'.
** ===================================================================
*/
#if !defined(LUA_STRFTIMEOPTIONS)	/* { */

/* JasperEngine (PATCHES.md 7): one list on every system, C99's and Windows' '#' */
#define LUA_STRFTIMEOPTIONS  "aAbBcCdDeFgGhHIjmMnprRStTuUVwWxXyYzZ%" \
    "||" "EcECExEXEyEY" "OdOeOHOIOmOMOSOuOUOVOwOWOy" \
    "#c#x#d#H#I#j#m#M#S#U#w#W#y#Y"  /* two-char options */

#endif					/* } */
/* }================================================================== */


/*
** {==================================================================
** Configuration for time-related stuff
** ===================================================================
*/

/*
** type to represent time_t in Lua
*/
#if !defined(LUA_NUMTIME)	/* { */

#define l_timet			lua_Integer
#define l_pushtime(L,t)		lua_pushinteger(L,(lua_Integer)(t))
#define l_gettime(L,arg)	luaL_checkinteger(L, arg)

#else				/* }{ */

#define l_timet			lua_Number
#define l_pushtime(L,t)		lua_pushnumber(L,(lua_Number)(t))
#define l_gettime(L,arg)	luaL_checknumber(L, arg)

#endif				/* } */


#if !defined(l_gmtime)		/* { */
/*
** By default, Lua uses gmtime/localtime, except when POSIX is available,
** where it uses gmtime_r/localtime_r
*/

#if defined(LUA_USE_POSIX)	/* { */

#define l_gmtime(t,r)		gmtime_r(t,r)
#define l_localtime(t,r)	localtime_r(t,r)

#else				/* }{ */

/* ISO C definitions */
#define l_gmtime(t,r)		((void)(r)->tm_sec, gmtime(t))
#define l_localtime(t,r)	((void)(r)->tm_sec, localtime(t))

#endif				/* } */

#endif				/* } */

/* }================================================================== */


/*
** {==================================================================
** Configuration for 'tmpnam':
** By default, Lua uses tmpnam except when POSIX is available, where
** it uses mkstemp.
** ===================================================================
*/
#if !defined(lua_tmpnam)	/* { */

#if defined(LUA_USE_POSIX)	/* { */

#include <unistd.h>

#define LUA_TMPNAMBUFSIZE	32

#if !defined(LUA_TMPNAMTEMPLATE)
#define LUA_TMPNAMTEMPLATE	"/tmp/lua_XXXXXX"
#endif

#define lua_tmpnam(b,e) { \
        strcpy(b, LUA_TMPNAMTEMPLATE); \
        e = mkstemp(b); \
        if (e != -1) close(e); \
        e = (e == -1); }

#else				/* }{ */

/* ISO C definitions */
#define LUA_TMPNAMBUFSIZE	L_tmpnam
#define lua_tmpnam(b,e)		{ e = (tmpnam(b) == NULL); }

#endif				/* } */

#endif				/* } */
/* }================================================================== */


#if !defined(l_system)
#if defined(LUA_USE_IOS)
/* Despite claiming to be ISO C, iOS does not implement 'system'. */
#define l_system(cmd) ((cmd) == NULL ? 0 : -1)
#else
#define l_system(cmd)	system(cmd)  /* default definition */
#endif
#endif


static int os_execute (lua_State *L) {
  const char *cmd = luaL_optstring(L, 1, NULL);
  int stat;
  errno = 0;
  stat = l_system(cmd);
  if (cmd != NULL)
    return luaL_execresult(L, stat);
  else {
    lua_pushboolean(L, stat);  /* true if there is a shell */
    return 1;
  }
}


static int os_remove (lua_State *L) {
  const char *filename = luaL_checkstring(L, 1);
  errno = 0;
  return luaL_fileresult(L, remove(filename) == 0, filename);
}


static int os_rename (lua_State *L) {
  const char *fromname = luaL_checkstring(L, 1);
  const char *toname = luaL_checkstring(L, 2);
  errno = 0;
  return luaL_fileresult(L, rename(fromname, toname) == 0, NULL);
}


static int os_tmpname (lua_State *L) {
  char buff[LUA_TMPNAMBUFSIZE];
  int err;
  lua_tmpnam(buff, err);
  if (l_unlikely(err))
    return luaL_error(L, "unable to generate a unique filename");
  lua_pushstring(L, buff);
  return 1;
}


static int os_getenv (lua_State *L) {
  lua_pushstring(L, getenv(luaL_checkstring(L, 1)));  /* if NULL push nil */
  return 1;
}


/* JasperEngine (PATCHES.md 6): real time on every system, not clock() { */
#if defined(_WIN32)

#include <windows.h>

static INIT_ONCE clockonce = INIT_ONCE_STATIC_INIT;
static LARGE_INTEGER clockstart;

static BOOL CALLBACK startclock (PINIT_ONCE once, PVOID param, PVOID *ctx) {
  (void)once; (void)param; (void)ctx;
  return QueryPerformanceCounter(&clockstart);
}

#define l_startclock()	InitOnceExecuteOnce(&clockonce, startclock, NULL, NULL)

static lua_Number l_realclock (void) {
  LARGE_INTEGER now, frequency;
  QueryPerformanceFrequency(&frequency);
  QueryPerformanceCounter(&now);
  return (lua_Number)(now.QuadPart - clockstart.QuadPart) /
         (lua_Number)frequency.QuadPart;
}

#else

#include <pthread.h>

static pthread_once_t clockonce = PTHREAD_ONCE_INIT;
static struct timespec clockstart;

/* CLOCK_MONOTONIC stops while a Linux or Android device sleeps; Apple's does not */
#if defined(__linux__)
#define l_clockid	CLOCK_BOOTTIME
#else
#define l_clockid	CLOCK_MONOTONIC
#endif

static void startclock (void) {
  clock_gettime(l_clockid, &clockstart);
}

#define l_startclock()	pthread_once(&clockonce, startclock)

static lua_Number l_realclock (void) {
  struct timespec now;
  clock_gettime(l_clockid, &now);
  return (lua_Number)(now.tv_sec - clockstart.tv_sec) +
         (lua_Number)(now.tv_nsec - clockstart.tv_nsec) / (lua_Number)1e9;
}

#endif


static int os_clock (lua_State *L) {
  lua_pushnumber(L, l_realclock());
  return 1;
}
/* } */


/*
** {======================================================
** Time/Date operations
** { year=%Y, month=%m, day=%d, hour=%H, min=%M, sec=%S,
**   wday=%w+1, yday=%j, isdst=? }
** =======================================================
*/

/*
** About the overflow check: an overflow cannot occur when time
** is represented by a lua_Integer, because either lua_Integer is
** large enough to represent all int fields or it is not large enough
** to represent a time that cause a field to overflow.  However, if
** times are represented as doubles and lua_Integer is int, then the
** time 0x1.e1853b0d184f6p+55 would cause an overflow when adding 1900
** to compute the year.
*/
static void setfield (lua_State *L, const char *key, int value, int delta) {
  #if (defined(LUA_NUMTIME) && LUA_MAXINTEGER <= INT_MAX)
    if (l_unlikely(value > LUA_MAXINTEGER - delta))
      luaL_error(L, "field '%s' is out-of-bound", key);
  #endif
  lua_pushinteger(L, (lua_Integer)value + delta);
  lua_setfield(L, -2, key);
}


static void setboolfield (lua_State *L, const char *key, int value) {
  if (value < 0)  /* undefined? */
    return;  /* does not set field */
  lua_pushboolean(L, value);
  lua_setfield(L, -2, key);
}


/*
** Set all fields from structure 'tm' in the table on top of the stack
*/
static void setallfields (lua_State *L, struct tm *stm) {
  setfield(L, "year", stm->tm_year, 1900);
  setfield(L, "month", stm->tm_mon, 1);
  setfield(L, "day", stm->tm_mday, 0);
  setfield(L, "hour", stm->tm_hour, 0);
  setfield(L, "min", stm->tm_min, 0);
  setfield(L, "sec", stm->tm_sec, 0);
  setfield(L, "yday", stm->tm_yday, 1);
  setfield(L, "wday", stm->tm_wday, 1);
  setboolfield(L, "isdst", stm->tm_isdst);
}


static int getboolfield (lua_State *L, const char *key) {
  int res;
  res = (lua_getfield(L, -1, key) == LUA_TNIL) ? -1 : lua_toboolean(L, -1);
  lua_pop(L, 1);
  return res;
}


static int getfield (lua_State *L, const char *key, int d, int delta) {
  int isnum;
  int t = lua_getfield(L, -1, key);  /* get field and its type */
  lua_Integer res = lua_tointegerx(L, -1, &isnum);
  if (!isnum) {  /* field is not an integer? */
    if (l_unlikely(t != LUA_TNIL))  /* some other value? */
      return luaL_error(L, "field '%s' is not an integer", key);
    else if (l_unlikely(d < 0))  /* absent field; no default? */
      return luaL_error(L, "field '%s' missing in date table", key);
    res = d;
  }
  else {
    if (!(res >= 0 ? res - delta <= INT_MAX : INT_MIN + delta <= res))
      return luaL_error(L, "field '%s' is out-of-bound", key);
    res -= delta;
  }
  lua_pop(L, 1);
  return (int)res;
}


static const char *checkoption (lua_State *L, const char *conv,
                                ptrdiff_t convlen, char *buff) {
  const char *option = LUA_STRFTIMEOPTIONS;
  int oplen = 1;  /* length of options being checked */
  for (; *option != '\0' && oplen <= convlen; option += oplen) {
    if (*option == '|')  /* next block? */
      oplen++;  /* will check options with next length (+1) */
    else if (memcmp(conv, option, oplen) == 0) {  /* match? */
      memcpy(buff, conv, oplen);  /* copy valid option to buffer */
      buff[oplen] = '\0';
      return conv + oplen;  /* return next item */
    }
  }
  luaL_argerror(L, 1,
    lua_pushfstring(L, "invalid conversion specifier '%%%s'", conv));
  return conv;  /* to avoid warnings */
}


/* JasperEngine (PATCHES.md 8): the same range on every system { */
static lua_Integer l_checktime (lua_State *L, int arg) {
  return luaL_checkinteger(L, arg);
}


#define DAYSECONDS	86400

static lua_Integer l_floordiv (lua_Integer a, lua_Integer b) {
  return a / b - (a % b < 0);
}


static int l_isleap (lua_Integer year) {
  return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}


/* days from 1970-01-01 to the first of March of 'year' */
static lua_Integer l_daystomarch (lua_Integer year) {
  return year * 365 + l_floordiv(year, 4) - l_floordiv(year, 100) +
         l_floordiv(year, 400) - 719468;
}


/* days from 1970-01-01 to the first day of a month (0 to 11) */
static lua_Integer l_daystomonth (lua_Integer year, int month) {
  int m = (month + 10) % 12;  /* counted from March */
  return l_daystomarch(month < 2 ? year - 1 : year) + (153 * m + 2) / 5;
}


/* the UTC date of any time; 0 when its year is no 'int' */
static int l_utcdate (lua_Integer t, struct tm *r) {
  lua_Integer days = l_floordiv(t, DAYSECONDS);
  int seconds = (int)(t % DAYSECONDS);
  lua_Integer year = l_floordiv(days, 146097) * 400 + 1970;
  int month = 11;
  time_t zero = 0;
  struct tm zerotm;
  if (seconds < 0)
    seconds += DAYSECONDS;
  *r = *l_gmtime(&zero, &zerotm);  /* what a system adds to 'tm' */
  year += l_floordiv(days - l_daystomonth(year, 0), 366);
  while (l_daystomonth(year + 1, 0) <= days)
    year++;
  if (year - 1900 < INT_MIN || year - 1900 > INT_MAX)
    return 0;
  while (l_daystomonth(year, month) > days)
    month--;
  r->tm_year = (int)(year - 1900);
  r->tm_mon = month;
  r->tm_mday = (int)(days - l_daystomonth(year, month)) + 1;
  r->tm_hour = seconds / 3600;
  r->tm_min = seconds / 60 % 60;
  r->tm_sec = seconds % 60;
  r->tm_yday = (int)(days - l_daystomonth(year, 0));
  r->tm_wday = (int)(days + 4 - l_floordiv(days + 4, 7) * 7);
  return 1;
}


/* a year every system knows, as long as 'year' and starting on the same weekday */
static lua_Integer l_likeyear (lua_Integer year) {
  lua_Integer like = 2008;
  while (l_isleap(like) != l_isleap(year) ||
         (l_daystomonth(like, 0) - l_daystomonth(year, 0)) % 7 != 0)
    like++;
  return like;
}


/* the local date of any time */
static int l_localdate (lua_Integer t, struct tm *r) {
  time_t st = (time_t)t;
  struct tm *stm = ((lua_Integer)st == t) ? l_localtime(&st, r) : NULL;
  if (stm == NULL) {
    lua_Integer year, like;
    struct tm utc;
    if (!l_utcdate(t, &utc))
      return 0;
    year = (lua_Integer)utc.tm_year + 1900;
    like = l_likeyear(year);
    st = (time_t)(t - (l_daystomonth(year, 0) - l_daystomonth(like, 0)) * DAYSECONDS);
    stm = l_localtime(&st, r);
    if (stm == NULL || stm->tm_year + (year - like) < INT_MIN ||
        stm->tm_year + (year - like) > INT_MAX)
      return 0;
    *r = *stm;
    r->tm_year = (int)(r->tm_year + (year - like));
    return 1;
  }
  if (stm != r)
    *r = *stm;
  return 1;
}


/* did 'mktime' answer -1 for the second before 1970, not for a failure? */
static int l_isminusone (const struct tm *r) {
  struct tm m;
  return l_localdate(-1, &m) && r->tm_year == m.tm_year && r->tm_mon == m.tm_mon &&
         r->tm_mday == m.tm_mday && r->tm_hour == m.tm_hour &&
         r->tm_min == m.tm_min && r->tm_sec == m.tm_sec;
}


/* the time of a local date, whose fields it brings into their ranges */
static int l_maketime (struct tm *date, lua_Integer *t) {
  struct tm tried = *date;
  time_t st = mktime(&tried);
  if (st == (time_t)-1 && !l_isminusone(&tried)) {
    lua_Integer months = (lua_Integer)date->tm_year * 12 + date->tm_mon;
    lua_Integer year = l_floordiv(months, 12) + 1900;
    lua_Integer days = l_daystomonth(year, (int)(months - (year - 1900) * 12)) +
                       date->tm_mday - 1;
    lua_Integer seconds = days * DAYSECONDS + (lua_Integer)date->tm_hour * 3600 +
                          (lua_Integer)date->tm_min * 60 + date->tm_sec;
    lua_Integer shift;
    int isdst = date->tm_isdst;
    if (!l_utcdate(seconds, &tried))
      return 0;
    year = (lua_Integer)tried.tm_year + 1900;
    shift = (l_daystomonth(year, 0) - l_daystomonth(l_likeyear(year), 0)) * DAYSECONDS;
    l_utcdate(seconds - shift, &tried);
    tried.tm_isdst = isdst;
    st = mktime(&tried);
    if (st == (time_t)-1)  /* that year is no 1969: a failure */
      return 0;
    *t = (lua_Integer)st + shift;
    return l_localdate(*t, date);
  }
  *date = tried;
  *t = (lua_Integer)st;
  return 1;
}
/* } */


/* maximum size for an individual 'strftime' item */
#define SIZETIMEFMT	250


/* JasperEngine (PATCHES.md 7): Windows' '#' options where strftime has none */
static size_t l_strftime (char *buff, size_t size, const char *cc,
                          const struct tm *stm) {
#if !defined(_WIN32)
  if (cc[1] == '#') {
    char plain[3];
    size_t len, zeros = 0;
    if (cc[2] == 'c')
      return strftime(buff, size, "%A, %B %d, %Y %H:%M:%S", stm);
    if (cc[2] == 'x')
      return strftime(buff, size, "%A, %B %d, %Y", stm);
    plain[0] = '%'; plain[1] = cc[2]; plain[2] = '\0';
    len = strftime(buff, size, plain, stm);
    while (zeros + 1 < len && buff[zeros] == '0')
      zeros++;  /* the number without its leading zeros */
    memmove(buff, buff + zeros, len - zeros);
    return len - zeros;
  }
#endif
  return strftime(buff, size, cc, stm);
}


/* JasperEngine (PATCHES.md 8): the years 'strftime' does not write the same everywhere */
static size_t l_strfdate (char *buff, size_t size, const char *cc,
                          const struct tm *stm) {
  lua_Integer year = (lua_Integer)stm->tm_year + 1900;
  lua_Integer like = 2000 + year - l_floordiv(year, 400) * 400;
  const char *parts;
  char *out = buff;
  struct tm tm;
  if (year >= 1000 && year <= 9999)
    return l_strftime(buff, size, cc, stm);
  tm = *stm;
  tm.tm_year = (int)(like - 1900);  /* the same calendar, 400 years on or more */
  switch (cc[strlen(cc) - 1]) {
    case 'G':
      l_strftime(buff, size, "%G", &tm);
      year += strtol(buff, NULL, 10) - like;
      /* FALLTHROUGH */
    case 'Y':
      return (size_t)lua_integer2str(buff, size, year);
    case 'C':
      return (size_t)lua_integer2str(buff, size, l_floordiv(year, 100));
    case 'F': parts = "Y-m-d"; break;
    case 'c': parts = (cc[1] == '#') ? "A, B d, Y T" : "a b e T Y"; break;
    case 'x':
      if (cc[1] == '#') { parts = "A, B d, Y"; break; }
      /* FALLTHROUGH */
    default:  /* nothing of the year but its last two digits */
      return l_strftime(buff, size, cc, &tm);
  }
  for (; *parts != '\0'; parts++) {
    char part[3] = "%";
    part[1] = *parts;
    if (isalpha((unsigned char)*parts))
      out += l_strfdate(out, size - (size_t)(out - buff), part, stm);
    else
      *out++ = *parts;
  }
  return (size_t)(out - buff);
}


static int os_date (lua_State *L) {
  size_t slen;
  const char *s = luaL_optlstring(L, 1, "%c", &slen);
  lua_Integer t = luaL_opt(L, l_checktime, 2, (lua_Integer)time(NULL));
  const char *se = s + slen;  /* 's' end */
  struct tm tmr, *stm = &tmr;
  int valid;
  if (*s == '!') {  /* UTC? */
    valid = l_utcdate(t, stm);
    s++;  /* skip '!' */
  }
  else
    valid = l_localdate(t, stm);
  if (!valid)  /* invalid date? */
    return luaL_error(L,
                 "date result cannot be represented in this installation");
  if (strcmp(s, "*t") == 0) {
    lua_createtable(L, 0, 9);  /* 9 = number of fields */
    setallfields(L, stm);
  }
  else {
    char cc[4];  /* buffer for individual conversion specifiers */
    luaL_Buffer b;
    cc[0] = '%';
    luaL_buffinit(L, &b);
    while (s < se) {
      if (*s != '%')  /* not a conversion specifier? */
        luaL_addchar(&b, *s++);
      else {
        size_t reslen;
        char *buff = luaL_prepbuffsize(&b, SIZETIMEFMT);
        s++;  /* skip '%' */
        s = checkoption(L, s, se - s, cc + 1);  /* copy specifier to 'cc' */
        reslen = l_strfdate(buff, SIZETIMEFMT, cc, stm);
        luaL_addsize(&b, reslen);
      }
    }
    luaL_pushresult(&b);
  }
  return 1;
}


static int os_time (lua_State *L) {
  lua_Integer t;
  int valid = 1;
  if (lua_isnoneornil(L, 1))  /* called without args? */
    t = (lua_Integer)time(NULL);  /* get current time */
  else {
    struct tm ts;
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_settop(L, 1);  /* make sure table is at the top */
    ts.tm_year = getfield(L, "year", -1, 1900);
    ts.tm_mon = getfield(L, "month", -1, 1);
    ts.tm_mday = getfield(L, "day", -1, 0);
    ts.tm_hour = getfield(L, "hour", 12, 0);
    ts.tm_min = getfield(L, "min", 0, 0);
    ts.tm_sec = getfield(L, "sec", 0, 0);
    ts.tm_isdst = getboolfield(L, "isdst");
    valid = l_maketime(&ts, &t);
    if (valid)
      setallfields(L, &ts);  /* update fields with normalized values */
  }
  if (!valid)
    return luaL_error(L,
                  "time result cannot be represented in this installation");
  lua_pushinteger(L, t);
  return 1;
}


static int os_difftime (lua_State *L) {
  lua_Integer t1 = l_checktime(L, 1);
  lua_Integer t2 = l_checktime(L, 2);
  lua_pushnumber(L, (lua_Number)t1 - (lua_Number)t2);
  return 1;
}

/* }====================================================== */


static int os_setlocale (lua_State *L) {
  static const int cat[] = {LC_ALL, LC_COLLATE, LC_CTYPE, LC_MONETARY,
                      LC_NUMERIC, LC_TIME};
  static const char *const catnames[] = {"all", "collate", "ctype", "monetary",
     "numeric", "time", NULL};
  const char *l = luaL_optstring(L, 1, NULL);
  int op = luaL_checkoption(L, 2, "all", catnames);
  lua_pushstring(L, setlocale(cat[op], l));
  return 1;
}


static int os_exit (lua_State *L) {
  int status;
  if (lua_isboolean(L, 1))
    status = (lua_toboolean(L, 1) ? EXIT_SUCCESS : EXIT_FAILURE);
  else
    status = (int)luaL_optinteger(L, 1, EXIT_SUCCESS);
  if (lua_toboolean(L, 2))
    lua_close(L);
  if (L) exit(status);  /* 'if' to avoid warnings for unreachable 'return' */
  return 0;
}


static const luaL_Reg syslib[] = {
  {"clock",     os_clock},
  {"date",      os_date},
  {"difftime",  os_difftime},
  {"execute",   os_execute},
  {"exit",      os_exit},
  {"getenv",    os_getenv},
  {"remove",    os_remove},
  {"rename",    os_rename},
  {"setlocale", os_setlocale},
  {"time",      os_time},
  {"tmpname",   os_tmpname},
  {NULL, NULL}
};

/* }====================================================== */



LUAMOD_API int luaopen_os (lua_State *L) {
  l_startclock();  /* JasperEngine (PATCHES.md 6) */
  luaL_newlib(L, syslib);
  return 1;
}

