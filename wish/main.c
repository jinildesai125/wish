//
//  main.c
//  wish
//
//  A small Unix shell: fork/exec, built-ins, redirection, pipes, job control.
//
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <errno.h>

#define MAX_LINE 1024
#define MAX_ARGS 64
#define MAX_COMMANDS 16
#define MAX_JOBS 32
#define MAX_HISTORY 100

char *history[MAX_HISTORY];
int history_count = 0;

typedef struct {
    int job_id;
    pid_t pid;      // last process in the pipeline
    pid_t pgid;     // process group of the whole pipeline
    char command[MAX_LINE];
    int running;    // 0 = empty slot, 1 = running, 2 = stopped
} Job;

void record_history(const char *line){
    const char *p = line;
    while (*p == ' ' || *p == '\t' || *p == '\n') p++;
    if (*p == '\0') return;
    
    int idx = history_count % MAX_HISTORY;
    free(history[idx]);
    history[idx] = strdup(line);
    if (history[idx] == NULL) return;
    
    size_t n = strlen(history[idx]);
    if (n > 0 && history[idx][n - 1] == '\n') history[idx][n - 1] = '\0';
    
    history_count++;
    
}

Job jobs[MAX_JOBS];
int next_job_id = 1;

// Find a job slot by id ("1" or "%1"), or the most recent job if arg is NULL.
// Returns the index into jobs[], or -1 if none matches.
int find_job(const char *arg) {
    int best = -1;
    if (arg == NULL) {
        for (int i = 0; i < MAX_JOBS; i++) {
            if (jobs[i].running != 0 && (best == -1 || jobs[i].job_id > jobs[best].job_id)) {
                best = i;
            }
        }
        return best;
    }
    if (arg[0] == '%') arg++;
    int id = atoi(arg);
    for (int i = 0; i < MAX_JOBS; i++) {
        if (jobs[i].running != 0 && jobs[i].job_id == id) return i;
    }
    return -1;
}

void sigchld_handler(int sig) {
    (void)sig;
    int saved_errno = errno;   // don't clobber errno in the interrupted code
    int status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
        for (int i = 0; i < MAX_JOBS; i++) {
            if (jobs[i].running && jobs[i].pid == pid) {
                jobs[i].running = 0;
            }
        }
    }
    errno = saved_errno;
}

int main(int arg_count, char **arg_vals) {
    char line[MAX_LINE];
    char *stage_argv[MAX_COMMANDS][MAX_ARGS];
    int stage_argc[MAX_COMMANDS];
    char *stage_input[MAX_COMMANDS];
    char *stage_output[MAX_COMMANDS];
    int stage_append[MAX_COMMANDS];

    signal(SIGCHLD, sigchld_handler);
    signal(SIGINT, SIG_IGN);
    signal(SIGTSTP, SIG_IGN);
    signal(SIGTTOU, SIG_IGN);
    signal(SIGTTIN, SIG_IGN);

    // While we fork and then wait on foreground children, SIGCHLD is blocked so
    // the handler can't reap a child out from under our own waitpid (or reap a
    // fast background job before it has been added to the job table).
    sigset_t chld_mask, old_mask;
    sigemptyset(&chld_mask);
    sigaddset(&chld_mask, SIGCHLD);
    
    FILE *input = stdin;
    int interactive = isatty(STDIN_FILENO);
    
    if (arg_count > 1) {
        input = fopen(arg_vals[1], "r");
        if (input == NULL) {
            perror("wish");
            return EXIT_FAILURE;
        }
        fcntl(fileno(input), F_SETFD, FD_CLOEXEC);
        interactive = 0;
    }

    while (1) {
        if (interactive) {
            printf("wish> ");
            fflush(stdout);
        }

        if (fgets(line, MAX_LINE, input) == NULL) {
            if (interactive) printf("\n");
            break;
        }
            
            if(interactive){
                record_history(line);
            }
        
        

        // check for background process identifier
        int background = 0;
        size_t len = strlen(line);

        // trim trailing newline
        if (len > 0 && line[len - 1] == '\n') {
            line[len - 1] = '\0';
            len--;
        }

        // check for trailing & (possibly with whitespace before it)
        while (len > 0 && (line[len - 1] == ' ' || line[len - 1] == '\t')) {
            len--;
        }

        if (len > 0 && line[len - 1] == '&') {
            background = 1;
            line[len - 1] = '\0';
        }

        // keep an untouched copy for the job table (strtok_r chops up `line`)
        char original_line[MAX_LINE];
        strncpy(original_line, line, MAX_LINE - 1);
        original_line[MAX_LINE - 1] = '\0';

        // split on pipes
        char *commands[MAX_COMMANDS];
        int num_commands = 0;
        char *pipe_saveptr;
        char *cmd_token = strtok_r(line, "|", &pipe_saveptr);
        while (cmd_token != NULL && num_commands < MAX_COMMANDS) {
            commands[num_commands++] = cmd_token;
            cmd_token = strtok_r(NULL, "|", &pipe_saveptr);
        }

        if (num_commands == 0) {
            continue;
        }

        int valid = 1;

        // parse each stage: tokenize + redirection scan
        for (int c = 0; c < num_commands; c++) {
            int argc = 0;
            char *raw_argv[MAX_ARGS];
            char *word_saveptr;
            char *token = strtok_r(commands[c], " \t\n", &word_saveptr);
            while (token != NULL && argc < MAX_ARGS - 1) {
                raw_argv[argc++] = token;
                token = strtok_r(NULL, " \t\n", &word_saveptr);
            }
            raw_argv[argc] = NULL;

            if (argc == 0) {
                valid = 0;
                break;
            }

            stage_input[c] = NULL;
            stage_output[c] = NULL;
            stage_append[c] = 0;

            int new_argc = 0;
            for (int i = 0; i < argc; i++) {
                if (strcmp(raw_argv[i], ">") == 0) {
                    i++;
                    if (i < argc) {
                        stage_output[c] = raw_argv[i];
                        stage_append[c] = 0;
                    }
                } else if (strcmp(raw_argv[i], ">>") == 0) {
                    i++;
                    if (i < argc) {
                        stage_output[c] = raw_argv[i];
                        stage_append[c] = 1;
                    }
                } else if (strcmp(raw_argv[i], "<") == 0) {
                    i++;
                    if (i < argc) {
                        stage_input[c] = raw_argv[i];
                    }
                } else {
                    stage_argv[c][new_argc++] = raw_argv[i];
                }
            }
            stage_argv[c][new_argc] = NULL;
            stage_argc[c] = new_argc;
        }

        if (!valid) {
            continue;
        }

        // every stage needs a command word (a stage that was only redirections has none)
        int has_empty_stage = 0;
        for (int c = 0; c < num_commands; c++) {
            if (stage_argc[c] == 0) {
                has_empty_stage = 1;
                break;
            }
        }
        if (has_empty_stage) {
            continue;
        }

        // built-ins only make sense for a single, non-piped command
        if (num_commands == 1) {
            char **clean_args = stage_argv[0];

            if (strcmp(clean_args[0], "exit") == 0) {
                exit(0);
            } else if (strcmp(clean_args[0], "cd") == 0) {
                if (stage_argc[0] < 2) {
                    fprintf(stderr, "wish: missing directory name\n");
                } else if (chdir(clean_args[1]) != 0) {
                    perror("wish: cd");
                }
                continue;
            } else if (strcmp(clean_args[0], "pwd") == 0) {
                int saved_output = -1;
                if (stage_output[0] != NULL) {
                    saved_output = dup(STDOUT_FILENO);
                    int fd = open(stage_output[0], O_WRONLY | O_CREAT | (stage_append[0] ? O_APPEND : O_TRUNC), 0644);
                    if (fd < 0) {
                        perror("wish: open");
                        close(saved_output);
                        continue;
                    }
                    dup2(fd, STDOUT_FILENO);
                    close(fd);
                }
                char cwd[1024];
                if (getcwd(cwd, sizeof(cwd)) != NULL) {
                    printf("%s\n", cwd);
                }
                if (saved_output != -1) {
                    fflush(stdout);
                    dup2(saved_output, STDOUT_FILENO);
                    close(saved_output);
                }
                continue;
            } else if (strcmp(clean_args[0], "jobs") == 0) {
                for (int i = 0; i < MAX_JOBS; i++) {
                    if (jobs[i].running == 1) {
                        printf("[%d] %d Running    %s\n", jobs[i].job_id, jobs[i].pid, jobs[i].command);
                    } else if (jobs[i].running == 2) {
                        printf("[%d] %d Stopped    %s\n", jobs[i].job_id, jobs[i].pid, jobs[i].command);
                    }
                }
                continue;
            } else if (strcmp(clean_args[0], "fg") == 0) {
                int idx = find_job(stage_argc[0] > 1 ? clean_args[1] : NULL);
                if (idx < 0) {
                    fprintf(stderr, "wish: fg: no such job\n");
                    continue;
                }
                Job *j = &jobs[idx];
                printf("%s\n", j->command);
                j->running = 1;

                // block SIGCHLD so the handler can't steal our waitpid results
                sigprocmask(SIG_BLOCK, &chld_mask, &old_mask);

                tcsetpgrp(STDIN_FILENO, j->pgid);   // terminal first, then wake the job
                kill(-j->pgid, SIGCONT);

                int stopped = 0;
                int interrupted = 0;
                while (1) {
                    int status = 0;
                    pid_t w = waitpid(-j->pgid, &status, WUNTRACED);
                    if (w < 0) break;               // no children left in the group
                    if (WIFSTOPPED(status)) { stopped = 1; break; }
                    if (WIFSIGNALED(status) && WTERMSIG(status) == SIGINT) interrupted = 1;
                }

                tcsetpgrp(STDIN_FILENO, getpgrp());

                if (interrupted) {
                    printf("\n");
                }

                if (stopped) {
                    j->running = 2;
                    printf("\n[%d]+  Stopped    %s\n", j->job_id, j->command);
                } else {
                    j->running = 0;
                }

                sigprocmask(SIG_SETMASK, &old_mask, NULL);
                continue;
            } else if (strcmp(clean_args[0], "bg") == 0) {
                int idx = find_job(stage_argc[0] > 1 ? clean_args[1] : NULL);
                if (idx < 0 || jobs[idx].running != 2) {
                    fprintf(stderr, "wish: bg: no stopped job\n");
                    continue;
                }
                kill(-jobs[idx].pgid, SIGCONT);
                jobs[idx].running = 1;
                printf("[%d]+ %s &\n", jobs[idx].job_id, jobs[idx].command);
                continue;
            } else if (strcmp(clean_args[0], "history") == 0) {
                int start = history_count > MAX_HISTORY ? history_count - MAX_HISTORY : 0;
                for (int i = start; i < history_count; i++){
                    printf("%5d %s\n", i + 1, history[i % MAX_HISTORY]);
                }
                continue;
            }
        }

        // create N-1 pipes
        int pipes[MAX_COMMANDS - 1][2];
        for (int i = 0; i < num_commands - 1; i++) {
            if (pipe(pipes[i]) < 0) {
                perror("wish: pipe");
                exit(1);
            }
        }

        pid_t pids[MAX_COMMANDS];
        pid_t pgid = 0;

        // from here until the job is waited on or recorded, SIGCHLD stays blocked
        sigprocmask(SIG_BLOCK, &chld_mask, &old_mask);

        for (int c = 0; c < num_commands; c++) {
            pids[c] = fork();

            if (pids[c] < 0) {
                perror("wish: fork");
                exit(1);
            }

            if (pids[c] == 0) {
                // CHILD: join the pipeline's process group
                pid_t mypid = getpid();
                setpgid(mypid, pgid == 0 ? mypid : pgid);

                // the signal mask survives exec, so undo the block before running
                sigprocmask(SIG_SETMASK, &old_mask, NULL);

                // the shell ignores these; the program we exec must not
                signal(SIGINT, SIG_DFL);
                signal(SIGTSTP, SIG_DFL);
                signal(SIGTTOU, SIG_DFL);
                signal(SIGTTIN, SIG_DFL);

                // wire this stage into the pipeline
                if (c > 0) {
                    dup2(pipes[c - 1][0], STDIN_FILENO);
                }
                if (c < num_commands - 1) {
                    dup2(pipes[c][1], STDOUT_FILENO);
                }

                // close every pipe fd now that dup2 has made the copies we need
                for (int i = 0; i < num_commands - 1; i++) {
                    close(pipes[i][0]);
                    close(pipes[i][1]);
                }

                // explicit redirection overrides pipe wiring
                if (stage_input[c] != NULL) {
                    int fd = open(stage_input[c], O_RDONLY);
                    if (fd < 0) {
                        perror("wish: input redirection");
                        exit(1);
                    }
                    dup2(fd, STDIN_FILENO);
                    close(fd);
                }
                if (stage_output[c] != NULL) {
                    int fd = open(stage_output[c], O_WRONLY | O_CREAT | (stage_append[c] ? O_APPEND : O_TRUNC), 0644);
                    if (fd < 0) {
                        perror("wish: output redirection");
                        exit(1);
                    }
                    dup2(fd, STDOUT_FILENO);
                    close(fd);
                }

                execvp(stage_argv[c][0], stage_argv[c]);
                fprintf(stderr, "wish: %s: command not found\n", stage_argv[c][0]);
                exit(1);
            } else {
                // PARENT: also set the group, to close the fork/setpgid race
                if (c == 0) {
                    pgid = pids[0];
                }
                setpgid(pids[c], pgid);
            }
        }

        // parent closes every pipe fd, it needs none of them
        for (int i = 0; i < num_commands - 1; i++) {
            close(pipes[i][0]);
            close(pipes[i][1]);
        }

        if (!background) {
            // foreground: give the job the terminal and wait for it
            tcsetpgrp(STDIN_FILENO, pgid);

            int stopped = 0;
            int interrupted = 0;
            for (int c = 0; c < num_commands; c++) {
                int status = 0;
                waitpid(pids[c], &status, WUNTRACED);
                if (WIFSTOPPED(status)) {
                    stopped = 1;
                } else if (WIFSIGNALED(status) && WTERMSIG(status) == SIGINT) {
                    interrupted = 1;
                }
            }

            tcsetpgrp(STDIN_FILENO, getpgrp());

            // the terminal echoes ^C but doesn't start a new line; do it ourselves
            if (interrupted) {
                printf("\n");
            }

            if (stopped) {
                int slot = -1;
                for (int i = 0; i < MAX_JOBS; i++) {
                    if (!jobs[i].running) { slot = i; break; }
                }
                if (slot != -1) {
                    jobs[slot].job_id = next_job_id++;
                    jobs[slot].pid = pids[num_commands - 1];
                    jobs[slot].pgid = pgid;
                    jobs[slot].running = 2;
                    strncpy(jobs[slot].command, original_line, MAX_LINE - 1);
                    jobs[slot].command[MAX_LINE - 1] = '\0';
                    printf("\n[%d]+  Stopped    %s\n", jobs[slot].job_id, jobs[slot].command);
                }
            }
        } else {
            // background: record it in the job table and keep prompting
            int slot = -1;
            for (int i = 0; i < MAX_JOBS; i++) {
                if (!jobs[i].running) {
                    slot = i;
                    break;
                }
            }
            if (slot != -1) {
                jobs[slot].job_id = next_job_id++;
                jobs[slot].pid = pids[num_commands - 1];
                jobs[slot].pgid = pgid;     // needed by fg/bg
                jobs[slot].running = 1;
                strncpy(jobs[slot].command, original_line, MAX_LINE - 1);
                jobs[slot].command[MAX_LINE - 1] = '\0';
                printf("[%d] %d\n", jobs[slot].job_id, jobs[slot].pid);
            }
        }

        // job is recorded or finished: let the handler run again. Any SIGCHLD that
        // arrived while blocked is delivered now and the handler reaps what's left.
        sigprocmask(SIG_SETMASK, &old_mask, NULL);
    }
    
    if (input != stdin) fclose(input);
    return EXIT_SUCCESS;
}
