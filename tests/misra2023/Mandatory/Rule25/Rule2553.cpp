// MISRA C++:2023 Rule 25-5-3
// The pointer returned by the C++ Standard Library functions asctime, ctime,
// gmtime, localtime, localeconv, getenv, setlocale or strerror must not be used
// following a subsequent call to the same function
//
// The checker reports a
// violation when these events happen in this sequence:
// You point to the buffer returned from a nonreentrant standard function such
// as getenv or setlocale. user = getenv("USER"); You call that nonreentrant
// standard function or its matching pair again. user2 = getenv("USER2"); You
// use or dereference the pointer from the first step expecting the buffer to
// remain unmodified since that step. In the meantime, the call in the second
// step has modified the buffer. For instance: var=*user; In some cases, a
// violation can appear when you do not call the getenv function a second time
// but simply return the pointer. For example: char* func() {
//     user=getenv("USER");
//     .
//     .
//     return user;
//}

#include <cstdlib>
#include <cstring>

int func() {
  int result = 0;

  char *home = getenv("HOME"); /* First call */
  if (home != NULL) {
    char *user = NULL;
    char *user_name_from_home = strrchr(home, '/');

    if (user_name_from_home != NULL) {
      user = getenv("USER"); /* Second call */
      if ((user != NULL) &&
          (strcmp(user, user_name_from_home) == 0)) // Noncompliant
      {
        result = 1;
      }
    }
  }
  return result;
}