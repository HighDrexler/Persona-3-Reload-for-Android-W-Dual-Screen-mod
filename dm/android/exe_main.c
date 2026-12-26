// The headless program's entry (build.py renames main.c's main to dm_main, which the app's library calls; a test program run from adb starts here)
int dm_main(int argc, char **argv);
__attribute__((weak)) int main(int argc, char **argv) { return dm_main(argc, argv); }
