/* Guest of tests/integration/image_login.sh: stays alive for a while (a running session on an image). usage: sleep_guest SECONDS  SPDX-License-Identifier: Apache-2.0 */
#include <stdlib.h>
#include <unistd.h>
int main(int argc, char **argv) { sleep(argc > 1 ? (unsigned) atoi(argv[1]) : 1); return 0; }
