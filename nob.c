#define NOB_IMPLEMENTATION
#include "nob.h"
#define FLAG_IMPLEMENTATION
#include "flag.h"

// Some folder paths that we use throughout the build process.
#define BUILD_FOLDER "build/"
#define SRC_FOLDER   "src/"

Cmd cmd = {0};

static void usage(void)
{
    fprintf(stderr, "Usage: %s [<FLAGS>] [--] [<program args>]\n", flag_program_name());
    fprintf(stderr, "FLAGS:\n");
    flag_print_options(stderr);
}

int main(int argc, char **argv)
{
    GO_REBUILD_URSELF(argc, argv);

    bool run = false;
    bool help = false;
    flag_bool_var(&run, "run", false, "Run the program after compilation.");
    flag_bool_var(&help, "help", false, "Print this help message.");

    if (!flag_parse(argc, argv)) {
        usage();
        flag_print_error(stderr);
        return 1;
    }

    if (help) {
        usage();
        return 0;
    }

    // It's better to keep all the building artifacts in a separate build folder. Let's create it if it
    // does not exist yet.
    //
    // Majority of the nob command return bool which indicates whether operation has failed or not (true -
    // success, false - failure). If the operation returned false you don't need to log anything, the
    // convention is usually that the function logs what happened to itself. Just do
    // `if (!nob_function()) return;`
    if (!nob_mkdir_if_not_exists(BUILD_FOLDER)) return 1;

    #ifdef _WIN32
        cmd_append(&cmd, "gcc");
        cmd_append(&cmd, "-Wall", "-Wextra", "-ggdb");
        cmd_append(&cmd, "-I./raylib-5.5_win64_mingw-w64/include/", "-I.");
        cmd_append(&cmd, "-o", BUILD_FOLDER"visualizer.exe", SRC_FOLDER"visualizer.c");
        cmd_append(&cmd, "-L./raylib-5.5_win64_mingw-w64/lib/");
        
        // 1. 强制静态链接 raylib（对应 libraylib.a）
        cmd_append(&cmd, "-l:libraylib.a");
        
        // 2. Windows 图形与多媒体底层系统库（动态链接至系统自带 DLL，顺序必须在 raylib 之后）
        cmd_append(&cmd, "-lopengl32", "-lgdi32", "-lwinmm");
        
        // 3. 静态链接 MinGW 运行时库，防止运行时报缺少 libwinpthread-1.dll / libgcc_s_seh-1.dll
        cmd_append(&cmd, "-static-libgcc", "-Wl,-Bstatic", "-lpthread", "-Wl,-Bdynamic");
    #else
        cmd_append(&cmd, "cc");
        cmd_append(&cmd, "-Wall", "-Wextra", "-ggdb");
        cmd_append(&cmd, "-I./raylib-5.5_linux_amd64/include/", "-I.");
        cmd_append(&cmd, "-o", BUILD_FOLDER"visualizer", SRC_FOLDER"visualizer.c");
        cmd_append(&cmd, "-L./raylib-5.5_linux_amd64/lib/");
        cmd_append(&cmd, "-l:libraylib.a");
        cmd_append(&cmd, "-lm", "-ldl", "-lpthread");
    #endif

    // nob_cc_flags(&cmd);
    // nob_cc_output(&cmd, BUILD_FOLDER "visualizer");
    // nob_cc_inputs(&cmd, SRC_FOLDER "visualizer.c");

    if (!cmd_run(&cmd)) return 1;

    return 0;
}
