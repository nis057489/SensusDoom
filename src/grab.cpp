/* grab.cpp - a one-shot, NON-DESTRUCTIVE utility: copy the CarPlay / Android Auto
 * binaries (and a listing of the interesting directories) from the IHU to a USB
 * stick, for off-car analysis of the 3.2 projection stack. It only READS unit
 * files and WRITES to the stick; it deletes nothing.
 *
 * Built on the OpenIHU SDK + the SensusDoom scaffolding (same toolchain). */
#include <ihu/ihu.h>
#include "qt_min.h"

inline void *operator new(unsigned int, void *p) { return p; }
void operator delete(void *) noexcept {}
void operator delete(void *, unsigned int) noexcept {}

static QString qs(const wchar_t *s) { return QString::fromWCharArray((const ushort_t *)s, (int)ihu_wcslen(s)); }

static wchar_t g_stick[280];                         /* "\UHxxxx" (stick root, no trailing backslash) */

/* the projection stack on a 3.2 unit (from oihu-stage.log) + the 3.0-era names,
 * copied only when present, so the same tool works on either generation */
static const wchar_t *k_files[] = {
  L"DiPO.exe", L"DipoClient.dll", L"DiPOAdapter.dll",
  L"AndroidAuto.exe", L"AndroidAutoAdapter.dll", L"APDManagerLib.dll",
  L"DipoSourceFilter.dll", L"DecoderFilterH264.dll", L"DTDVideoRenderer.dll",
  L"HMIManager.exe", L"HMImanager.exe", L"layoutCreators.dat",
  0
};
/* directories the projection files are known/likely to live in */
static const wchar_t *k_dirs[] = { L"\\SD2\\APL", L"\\Windows", L"\\HDD3", 0 };

static bool find_stick(void)
{
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(L"\\UH*", &fd);
  if (h == INVALID_HANDLE_VALUE) return false;
  wsprintfW(g_stick, L"\\%s", fd.cFileName);
  FindClose(h);
  return true;
}

static bool copy_file(const wchar_t *from, const wchar_t *to)
{
  static BYTE buf[16384];
  DWORD n, put;
  HANDLE a = CreateFileW(from, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
  if (a == INVALID_HANDLE_VALUE) return false;
  HANDLE b = CreateFileW(to, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
  if (b == INVALID_HANDLE_VALUE) { CloseHandle(a); return false; }
  bool ok = true;
  while (ReadFile(a, buf, sizeof buf, &n, 0) && n) if (!WriteFile(b, buf, n, &put, 0)) { ok = false; break; }
  FlushFileBuffers(b); CloseHandle(b); CloseHandle(a);
  return ok;
}

static void list_dir(const wchar_t *dir)
{
  wchar_t pat[300];
  WIN32_FIND_DATAW fd;
  wsprintfW(pat, L"%s\\*", dir);
  HANDLE h = FindFirstFileW(pat, &fd);
  if (h == INVALID_HANDLE_VALUE) { ihu_log(L"[grab] listing %s: none (err %u)", dir, GetLastError()); return; }
  ihu_log(L"[grab] --- listing %s ---", dir);
  do {
    bool d = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    ihu_log(L"  %s%s  %u", fd.cFileName, d ? L"\\" : L"", fd.nFileSizeLow);
  } while (FindNextFileW(h, &fd));
  FindClose(h);
}

/* How the unit's own apps start the navigation: the interface they use and the code of the stock apps that do it. Only
 * programs and scripts, only from the "app" folders: what an app has stored about its user is in "data" and is left alone. */
static bool wanted(const wchar_t *name)
{
  static const wchar_t *const k_ext[] = { L".qml", L".js", L".exe", L".dll", L".ini", L"qmldir", 0 };
  int n = (int)ihu_wcslen(name);
  for (int i = 0; k_ext[i]; i++) {
    int m = (int)ihu_wcslen(k_ext[i]), k = 0;
    if (n < m) continue;
    for (; k < m; k++) { wchar_t c = name[n - m + k]; if (c >= L'A' && c <= L'Z') c += 32; if (c != k_ext[i][k]) break; }
    if (k == m) return true;
  }
  return false;
}

static int copy_tree(const wchar_t *from, const wchar_t *to, int depth)
{
  WIN32_FIND_DATAW *fd = (WIN32_FIND_DATAW *)ihu_alloc(sizeof(WIN32_FIND_DATAW));
  wchar_t *a = (wchar_t *)ihu_alloc(600 * sizeof(wchar_t)), *b = (wchar_t *)ihu_alloc(600 * sizeof(wchar_t));
  int copied = 0;
  if (!fd || !a || !b || depth > 8 || ihu_wcslen(from) > 240 || ihu_wcslen(to) > 240) return 0;
  wsprintfW(a, L"%s\\*", from);
  HANDLE h = FindFirstFileW(a, fd);
  if (h == INVALID_HANDLE_VALUE) { ihu_log(L"[grab] none  %s", from); return 0; }
  CreateDirectoryW(to, 0);
  do {
    if (fd->cFileName[0] == L'.') continue;
    wsprintfW(a, L"%s\\%s", from, fd->cFileName);
    wsprintfW(b, L"%s\\%s", to, fd->cFileName);
    if (fd->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) copied += copy_tree(a, b, depth + 1);
    else if (wanted(fd->cFileName) && fd->nFileSizeLow < 8u * 1024u * 1024u) {
      bool ok = copy_file(a, b);
      copied += ok;
      if (!ok) ihu_log(L"[grab] FAIL  %s", a);
    }
  } while (FindNextFileW(h, fd));
  FindClose(h);
  return copied;
}

static void grab_navigation(void)
{
  static const wchar_t *const k_dll[] = { L"QtVictoriaIF.dll", L"IVIExtension.dll", L"IPILib.dll", 0 };
  static const struct { const wchar_t *id, *name; } k_app[] = { { L"0x00000011", L"LocalSearch" }, { L"0x00000026", L"Yelp" }, { L"0x00000014", L"WikiLocations" } };
  wchar_t dst[300], from[300], to[320];
  wsprintfW(dst, L"%s\\navigation", g_stick);
  CreateDirectoryW(dst, 0);
  for (int i = 0; k_dll[i]; i++)
    for (int d = 0; d < 2; d++) {
      wsprintfW(from, L"%s\\%s", k_dirs[d], k_dll[i]);
      if (!ihu_file_exists(from)) continue;
      wsprintfW(to, L"%s\\%s", dst, k_dll[i]);
      ihu_log(L"[grab] %s  %s", copy_file(from, to) ? L"OK  " : L"FAIL", from);
      break;
    }
  for (unsigned i = 0; i < sizeof k_app / sizeof k_app[0]; i++) {
    wsprintfW(from, L"\\HDD3\\Qt\\%s\\app", k_app[i].id);
    wsprintfW(to, L"%s\\%s", dst, k_app[i].name);
    ihu_log(L"[grab] %s: %d file(s)", k_app[i].name, copy_tree(from, to, 0));
  }
}

static void grab(void)
{
  if (!find_stick()) { ihu_log(L"[grab] no USB stick (\\UH*) found - leave it in and reopen"); return; }
  ihu_log(L"[grab] stick at %s", g_stick);

  wchar_t dst_dir[300];
  wsprintfW(dst_dir, L"%s\\carplay", g_stick);
  CreateDirectoryW(dst_dir, 0);

  int copied = 0;
  for (int d = 0; k_dirs[d]; d++) {
    for (int i = 0; k_files[i]; i++) {
      wchar_t from[300], to[320];
      wsprintfW(from, L"%s\\%s", k_dirs[d], k_files[i]);
      if (!ihu_file_exists(from)) continue;
      wsprintfW(to, L"%s\\%s", dst_dir, k_files[i]);     /* flat dir; first hit wins */
      bool ok = ihu_file_exists(to) ? true : copy_file(from, to);
      if (ok) copied++;
      ihu_log(L"[grab] %s  %s", ok ? L"OK  " : L"FAIL", from);
    }
  }
  ihu_log(L"[grab] copied %d projection file(s) to %s", copied, dst_dir);

  grab_navigation();

  for (int d = 0; k_dirs[d]; d++) list_dir(k_dirs[d]);
  list_dir(L"\\HDD3\\Qt");
  list_dir(L"\\SD2");
}

extern "C" int ihu_main(void)
{
  static int argc = 1;
  static char arg0[] = "Grab";
  static char *argv[] = { arg0, 0 };
  wchar_t dir[260], path[320], qdir[300], unitlog[320];
  int n = (int)GetModuleFileNameW(0, dir, 260);
  while (n > 0 && dir[n - 1] != L'\\') n--;
  dir[n] = 0;                                          /* "\HDD3\Qt\0x...\app\" */

  wsprintfW(unitlog, L"%sgrab.log", dir);
  DeleteFileW(unitlog);
  ihu_log_to_file(unitlog);
  ihu_log(L"[grab] start, exe dir %s", dir);

  grab();

  /* land the full log (incl. the directory listings) on the stick too */
  if (g_stick[0]) {
    wchar_t to[300];
    wsprintfW(to, L"%s\\grab.log", g_stick);
    copy_file(unitlog, to);
  }

  /* a minimal view so the tile behaves and the user gets feedback */
  new (ihu_alloc(1024)) QGuiApplication(argc, argv, 0x050100);
  QQuickView *view = new (ihu_alloc(1024)) QQuickView(0);
  wsprintfW(qdir, L"%sqml", dir);
  view->engine()->addImportPath(qs(qdir));
  view->setResizeMode(QQuickView::SizeRootObjectToView);
  wsprintfW(path, L"%sqml\\main.qml", dir);
  view->setSource(QUrl::fromLocalFile(qs(path)));
  view->window()->resize(768, 1024);
  view->window()->show();
  ihu_log(L"[grab] view shown, entering event loop");
  return QGuiApplication::exec();
}
