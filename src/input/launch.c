/*
 * FossDive -- detached application launch for launch_app and open_url.
 *
 * The process is started without a shell, with stdin/stdout/stderr redirected
 * to /dev/null. A close-on-exec pipe reports execvp() failures back to the
 * caller; on success the pipe closes during exec and the launch succeeds.
 */
#include "internal.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

int sd_launch_process(char *const argv[], sd_error_t *err)
{
    if (argv == NULL || argv[0] == NULL || argv[0][0] == '\0') {
        sd_error_set(err, SD_ECODE_INVALID_PARAMETER, "No command was provided to launch.");
        return SD_ERR;
    }

    int pipefd[2];
    if (pipe2(pipefd, O_CLOEXEC) != 0) {
        sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Cannot create launch pipe: %s",
                     strerror(errno));
        return SD_ERR;
    }

    pid_t pid = fork();
    if (pid < 0) {
        int saved = errno;
        close(pipefd[0]);
        close(pipefd[1]);
        sd_error_set(err, SD_ECODE_FILE_IO_ERROR, "Cannot fork to launch '%s': %s", argv[0],
                     strerror(saved));
        return SD_ERR;
    }

    if (pid == 0) {
        /* First child: start a new session, then double-fork so the process is
         * reparented and cannot leave a zombie in the agent process. */
        close(pipefd[0]);
        (void)setsid();
        pid_t grandchild = fork();
        if (grandchild < 0) {
            int saved = errno;
            ssize_t ignored = write(pipefd[1], &saved, sizeof(saved));
            (void)ignored;
            _exit(127);
        }
        if (grandchild > 0) {
            _exit(0);
        }
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            (void)dup2(devnull, STDIN_FILENO);
            (void)dup2(devnull, STDOUT_FILENO);
            (void)dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) {
                close(devnull);
            }
        }
        execvp(argv[0], argv);
        int saved = errno;
        ssize_t ignored = write(pipefd[1], &saved, sizeof(saved));
        (void)ignored;
        _exit(127);
    }

    close(pipefd[1]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }

    int child_errno = 0;
    ssize_t got = 0;
    for (;;) {
        got = read(pipefd[0], &child_errno, sizeof(child_errno));
        if (got < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
    close(pipefd[0]);
    if (got == (ssize_t)sizeof(child_errno)) {
        sd_error_set(err, SD_ECODE_LAUNCH_FAILED, "Cannot launch '%s': %s", argv[0],
                     strerror(child_errno));
        return SD_ERR;
    }
    if (got < 0) {
        sd_error_set(err, SD_ECODE_LAUNCH_FAILED, "Cannot launch '%s': %s", argv[0],
                     strerror(errno));
        return SD_ERR;
    }
    return SD_OK;
}
