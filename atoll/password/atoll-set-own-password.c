/*
 * atoll-set-own-password: changes the calling user's own password, after checking the current one, for the PIN
 * (or password) that unlocks an Atoll phone. It does what passwd(1) does, without passwd's length and similarity rules
 * for a user (a PIN is four digits) and without a terminal.
 *
 * Origin: VibeOS Settings' vibeos-set-own-password (apps/settings/src/vibeos-set-own-password.c in
 * https://github.com/pulpoff/vibeos), GPL-3.0-or-later, copied so that a system without vibeos-settings (GNOME
 * Settings conflicts with it) still has it. Renamed to Atoll's names, so that it never collides with VibeOS's files.
 * Changed from the original: VibeOS's Swipe lock (the group vibeos-swipe) does not exist in Atoll and is gone; the
 * password's form is no argument from the caller but decided here from the new secret (see below).
 *
 * Run through pkexec only. polkit's action org.atoll.set-own-password (its exec.path is this program) is granted
 * without a prompt to a process in the active local session and to nothing else (the .policy's defaults and
 * 50-atoll-set-own-password.rules), so nothing about it is a password text box: the caller has already asked for the
 * current PIN or password. That grant is safe because this program trusts nothing from its caller but the two
 * secrets:
 *
 *   - the user is the one pkexec names (PKEXEC_UID), never an argument; root's own password is refused;
 *   - the current secret is checked through PAM (the atoll-set-own-password service: common-auth and common-account)
 *     before anything changes, with pam_unix's delay after a wrong one;
 *   - the new one is set by pam_chauthtok as root, through pam_unix alone (the service's password stage), so the
 *     shadow file is written the way passwd writes it.
 *
 * So whoever can run it can do nothing that passwd does not let them do already, given the current secret.
 *
 * The new password's form is kept as root keeps the rest, in FORM_DIR/USER (root's, 0644, written to a new file and
 * renamed over the old one): "pin N" when the new secret is 4 to 12 digits (N of them), "password" otherwise, a longer
 * row of digits too. The lock screen reads it to choose the PIN pad or the keyboard, and submits a PIN at its N-th
 * digit without Enter (12 is the longest PIN pad gnome-shell-mobile's atoll-pin-length draws; past it the pad would
 * submit at its default length, a wrong attempt every time). It is decided here from the secret itself, never from an argument, so it cannot
 * say something the password is not. It is written once the password is the new one; a wrong current secret leaves it
 * untouched.
 *
 * The one rule on a new secret: 4 to 127 bytes. A PIN is digits only, a password anything else; a password has no
 * composition rule (that is what skipping pwquality is for).
 *
 * The first boot: a freshly installed image carries the password VibeOS's README publishes, so there is no secret of
 * the user's own to ask for, and asking for the published one would teach it as the PIN. image/system.sh writes the
 * form file of the image's user as "first" before the image ever runs, and while it says that, and only then, an empty
 * current secret is accepted and PAM is not asked to authenticate: the session is being asked for its first PIN. The
 * bypass is exactly as wide as that file:
 *
 *   - it is read through FORM_BASE and FORM_DIR, each opened O_DIRECTORY | O_NOFOLLOW and required to be root's and
 *     writable by nobody else, and the file itself O_NOFOLLOW, regular, root's, writable by nobody else: a user who
 *     could put it there could write the shadow file anyway;
 *   - it is only looked at when the current secret is empty, so a change that names a current secret is checked as
 *     before, mark or no mark;
 *   - keep_form() renames the new form ("pin N" or "password") over it in one step as the new secret is set, so the
 *     mark is gone the moment there is a secret to ask for, and a second call finds nothing to bypass.
 *
 * A phone that was upgraded rather than installed has no such file and behaves as it always did.
 *
 * Input, on stdin: the current secret, a NUL, the new one, a NUL; nothing else; the current one 0 to 127 bytes (empty
 * only on the first boot, see above), the new one 4 to 127. No argument.
 * Exit status: 0 changed; 1 the current secret is wrong (nothing changed); 2 PAM did not change it; 3 a wrong call
 * (not run by pkexec, root, no such user, an argument, the input malformed, an empty current secret without the mark);
 * 4 the new secret is set but the first-boot mark could not be taken away, so the next call would bypass PAM again.
 * pkexec itself exits 126 or 127 when polkit refuses.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <security/pam_appl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <syslog.h>
#include <unistd.h>

#define SERVICE "atoll-set-own-password"
#define MAX_SECRET 128
#define MIN_NEW 4
#define FORM_BASE "/var/lib/atoll"
#define FORM_SUB "screen-lock"
#define FORM_DIR FORM_BASE "/" FORM_SUB
/* what the form file says while the user has never chosen a secret: image/system.sh writes it */
#define FIRST_MARK "first"

enum { CHANGED = 0, WRONG_CURRENT = 1, NOT_CHANGED = 2, WRONG_CALL = 3, MARK_KEPT = 4 };

/* both secrets as read, and the one the conversation answers with now (the current one while authenticating, the new
 * one while changing) */
static char input[2 * MAX_SECRET + 1];
static const char *answer;

static void
wipe (void)
{
  explicit_bzero (input, sizeof input);
}

static int
converse (int n, const struct pam_message **msg, struct pam_response **resp, void *data)
{
  struct pam_response *r;

  (void) data;

  if (n <= 0 || !(r = calloc (n, sizeof *r)))
    return PAM_BUF_ERR;
  for (int i = 0; i < n; i++) {
    switch (msg[i]->msg_style) {
    case PAM_PROMPT_ECHO_OFF:
      /* "Password:", "New password:", "Retype new password:" */
      if (!answer || !(r[i].resp = strdup (answer)))
        goto fail;
      break;
    case PAM_ERROR_MSG:
    case PAM_TEXT_INFO:
      if (msg[i]->msg)
        fprintf (stderr, "%s\n", msg[i]->msg);
      break;
    default:
      /* asked for something typed in the clear (the user name is set already): there is nothing to answer with */
      goto fail;
    }
  }
  *resp = r;
  return PAM_SUCCESS;

fail:
  for (int i = 0; i < n; i++) {
    if (r[i].resp) {
      explicit_bzero (r[i].resp, strlen (r[i].resp));
      free (r[i].resp);
    }
  }
  free (r);
  return PAM_CONV_ERR;
}

/* the two secrets from stdin into `input`; the second one's offset in `second` */
static int
read_secrets (size_t *second)
{
  size_t len = 0;
  ssize_t got;

  while (len < sizeof input && (got = read (STDIN_FILENO, input + len, sizeof input - len)) != 0) {
    if (got < 0) {
      if (errno == EINTR)
        continue;
      return -1;
    }
    len += got;
  }
  if (len == sizeof input)
    return -1;                  /* longer than two secrets can be */
  /* "current\0new\0": the first NUL ends the current one, the second ends the input. An empty current one is read
   * here and refused in main() unless the first-boot mark is there */
  const char *nul = memchr (input, '\0', len);
  if (!nul || nul - input >= MAX_SECRET)
    return -1;
  *second = nul - input + 1;
  size_t rest = len - *second;
  const char *end = memchr (input + *second, '\0', rest);
  if (!end || end != input + len - 1 || (size_t) (end - (input + *second)) >= MAX_SECRET
      || (size_t) (end - (input + *second)) < MIN_NEW)
    return -1;
  return 0;
}

#define PIN_MAX 12

/* the PIN's length when @secret is a PIN (4 to PIN_MAX digits), 0 when it is a password */
static size_t
pin_length_of (const char *secret)
{
  size_t n = strspn (secret, "0123456789");

  return !secret[n] && n >= 4 && n <= PIN_MAX ? n : 0;
}

/* FORM_DIR, opened only where nobody but root could have put anything in the way: it and FORM_BASE are directories,
 * root's, and writable by nobody else. The caller closes it. -1 when they are not that, or are not there yet */
static int
open_form_dir (void)
{
  struct stat st;
  int base, dir = -1;

  base = open (FORM_BASE, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  if (base < 0)
    return -1;
  if (fstat (base, &st) == 0 && st.st_uid == 0 && !(st.st_mode & (S_IWGRP | S_IWOTH)))
    dir = openat (base, FORM_SUB, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  close (base);
  if (dir < 0)
    return -1;
  if (fstat (dir, &st) == 0 && st.st_uid == 0 && !(st.st_mode & (S_IWGRP | S_IWOTH)))
    return dir;
  close (dir);
  return -1;
}

/* whether @user's form file is the first-boot mark: a regular file of root's, writable by nobody else, saying
 * FIRST_MARK and nothing besides. Anything else (no file, another form, a symbolic link, one more word, a file
 * someone else may write) is a no, and with it the current secret is checked as always */
static int
first_mark_present (const char *user)
{
  char text[sizeof FIRST_MARK + 8];
  struct stat st;
  int dir, fd;
  ssize_t got;

  dir = open_form_dir ();
  if (dir < 0)
    return 0;
  fd = openat (dir, user, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
  close (dir);
  if (fd < 0)
    return 0;
  got = fstat (fd, &st) == 0 && S_ISREG (st.st_mode) && st.st_uid == 0 && !(st.st_mode & (S_IWGRP | S_IWOTH))
    ? read (fd, text, sizeof text - 1) : -1;
  close (fd);
  if (got < 0)
    return 0;
  text[got] = '\0';
  text[strcspn (text, "\r\n")] = '\0';
  return strcmp (text, FIRST_MARK) == 0;
}

/* the mark taken away where the form file could not be written over it: a bypass must not outlive the secret it set.
 * -1 when it is still there */
static int
drop_mark (const char *user)
{
  int dir, rc;

  dir = open_form_dir ();
  if (dir < 0)
    return -1;
  rc = unlinkat (dir, user, 0);
  close (dir);
  return rc == 0 || errno == ENOENT ? 0 : -1;
}

/* the form ("pin N" for a PIN of @pin_length digits, "password" for 0) kept for @user in FORM_DIR, written to a new file and renamed over the old one. Its
 * directories are made root's, 0755. The rename is also what takes the first-boot mark away, in the one step that
 * gives the user a secret of their own. -1 when it could not be kept */
static int
keep_form (const char *user, size_t pin_length)
{
  char path[sizeof FORM_DIR + 256 + 8], tmp[sizeof path + 8];
  int fd, ok;

  snprintf (path, sizeof path, "%s/%s", FORM_DIR, user);
  if ((mkdir (FORM_BASE, 0755) < 0 && errno != EEXIST) || (mkdir (FORM_DIR, 0755) < 0 && errno != EEXIST))
    return -1;
  snprintf (tmp, sizeof tmp, "%s.new", path);
  fd = open (tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644);
  if (fd < 0)
    return -1;
  ok = (pin_length ? dprintf (fd, "pin %zu\n", pin_length) : dprintf (fd, "password\n")) > 0 && fchmod (fd, 0644) == 0 && fsync (fd) == 0;
  ok = close (fd) == 0 && ok;
  if (!ok || rename (tmp, path) < 0) {
    unlink (tmp);
    return -1;
  }
  return 0;
}

int
main (int argc, char **argv)
{
  const char *caller = getenv ("PKEXEC_UID");
  char *end;
  unsigned long uid;
  struct passwd *pw;
  char user[256];
  size_t second;
  struct pam_conv conv = { converse, NULL };
  pam_handle_t *pam = NULL;
  size_t pin_length;
  int rc, status, first = 0;

  if (argc != 1 || getuid () != 0 || !caller || !*caller) {
    fprintf (stderr, "%s: run through pkexec, with the current and the new secret on stdin\n", argv[0]);
    return WRONG_CALL;
  }
  errno = 0;
  uid = strtoul (caller, &end, 10);
  if (errno || *end || uid == 0 || uid > (unsigned long) (uid_t) -2 || !(pw = getpwuid ((uid_t) uid))
      || strlen (pw->pw_name) >= sizeof user || strchr (pw->pw_name, '/')
      || !strcmp (pw->pw_name, ".") || !strcmp (pw->pw_name, "..")) {
    fprintf (stderr, "%s: not for this user\n", argv[0]);
    return WRONG_CALL;
  }
  strcpy (user, pw->pw_name);
  openlog ("atoll-set-own-password", LOG_PID, LOG_AUTHPRIV);

  /* the secrets stay out of swap and are wiped on the way out */
  mlock (input, sizeof input);
  atexit (wipe);
  if (read_secrets (&second) < 0) {
    fprintf (stderr, "%s: the input is not two secrets (the new one 4 to 127 bytes), each ending in a NUL\n", argv[0]);
    return WRONG_CALL;
  }
  pin_length = pin_length_of (input + second);
  /* no current secret: only the first boot, and only while the mark says so */
  if (!input[0]) {
    if (!first_mark_present (user)) {
      fprintf (stderr, "%s: no current secret, and %s/%s does not say %s\n", argv[0], FORM_DIR, user, FIRST_MARK);
      syslog (LOG_WARNING, "no current secret for %s and no first-boot mark: refused", user);
      return WRONG_CALL;
    }
    first = 1;
    syslog (LOG_NOTICE, "%s has no secret of its own yet (%s/%s says %s): setting the first one without a check", user,
            FORM_DIR, user, FIRST_MARK);
  }

  rc = pam_start (SERVICE, user, &conv, &pam);
  if (rc != PAM_SUCCESS) {
    fprintf (stderr, "%s: PAM: %s\n", argv[0], pam_strerror (pam, rc));
    return NOT_CHANGED;
  }
  pam_set_item (pam, PAM_RUSER, user);

  answer = input;
  /* the first secret of the image's user: nothing to authenticate against but the password its README publishes, so
   * PAM is asked only whether the account itself is usable */
  rc = first ? PAM_SUCCESS : pam_authenticate (pam, PAM_DISALLOW_NULL_AUTHTOK);
  if (rc == PAM_SUCCESS) {
    rc = pam_acct_mgmt (pam, 0);
    /* an expired password is what is being changed */
    if (rc == PAM_NEW_AUTHTOK_REQD)
      rc = PAM_SUCCESS;
    status = rc == PAM_SUCCESS ? CHANGED : NOT_CHANGED;
  } else {
    status = WRONG_CURRENT;
  }

  if (status == CHANGED) {
    answer = input + second;
    rc = pam_chauthtok (pam, PAM_SILENT);
    if (rc != PAM_SUCCESS) {
      fprintf (stderr, "%s: PAM: %s\n", argv[0], pam_strerror (pam, rc));
      status = NOT_CHANGED;
    }
  }
  answer = NULL;
  pam_end (pam, rc);
  wipe ();
  /* the password is the new one: its form with it. Not kept is no failure of the change: the lock screen asks for a
   * PIN pad by default */
  if (status == CHANGED) {
    if (keep_form (user, pin_length) < 0) {
      fprintf (stderr, "%s: %s/%s: %s\n", argv[0], FORM_DIR, user, strerror (errno));
      /* the mark outliving the secret it set would let the next call skip PAM again: take it away by itself, and say
       * so loudly when even that fails */
      if (first && drop_mark (user) < 0) {
        fprintf (stderr, "%s: %s/%s still says %s\n", argv[0], FORM_DIR, user, FIRST_MARK);
        syslog (LOG_ERR, "the password of %s is the new one, but %s/%s still says %s", user, FORM_DIR, user, FIRST_MARK);
        status = MARK_KEPT;
      }
    } else {
      syslog (LOG_NOTICE, "the password of %s is now a %s", user, pin_length ? "PIN" : "password");
    }
  }
  return status;
}
