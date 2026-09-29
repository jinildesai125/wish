#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>

#define MAX_LINE 1024
#define MAX_ARGS 64
#define MAX_COMMANDS 16
#define MAX_JOBS 32

typedef struct{
    int job_id;
    pid_t pid;
    char command[MAX_LINE];
    int running;
} Job;

Job jobs[MAX_JOBS];
int next_job_id = 1;

void sigchld_handler(int sig) {
    (void)sig;
    int status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
        for (int i = 0; i < MAX_JOBS; i++) {
            if (jobs[i].running && jobs[i].pid == pid) {
                jobs[i].running = 0;
            }
        }
    }
}

int main(void) {
    char line[MAX_LINE];
    char *stage_argv[MAX_COMMANDS][MAX_ARGS];
    int stage_argc[MAX_COMMANDS];
    char *stage_input[MAX_COMMANDS];
    char *stage_output[MAX_COMMANDS];
    int stage_append[MAX_COMMANDS];
    
    signal(SIGCHLD, sigchld_handler);

    while (1) {
        printf("wish> ");
        fflush(stdout);

        if (fgets(line, MAX_LINE, stdin) == NULL) {
            printf("\n");
            break;
        }
        
        //check for background process identifier
        int background = 0;
        size_t len = strlen(line);
        
        //trimming trailing newline
        if (len > 0 && line[len-1] == '\n') {
            line[len-1] = '\0';
            len--;
        }
        
        //check for trailing & (possibly with trailing whitespace before it)
        while (len > 0 && (line[len - 1] == ' ' || line[len - 1] == '\t')) {
            len--;
        }
        
        if (len > 0 && line[len-1] == '&') {
            background = 1;
            line[len - 1] = '\0';
        }
        
        char original_line[MAX_LINE];
        strncpy(original_line, line, MAX_LINE - 1);
        original_line[MAX_LINE - 1] = '\0';

        //split on pipes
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

        //parse each stage: tokenize + redirection scan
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

        //built-ins only make sense for a single, non-piped command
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
            }
            else if (strcmp(clean_args[0], "jobs") == 0){
                for (int i = 0; i < MAX_JOBS; i++) {
                    if (jobs[i].running) {
                        printf("[%d] %d Running    %s\n", jobs[i].job_id, jobs[i].pid, jobs[i].command);
                    }
                }
            }
        }

        //create N-1 pipes
        int pipes[MAX_COMMANDS - 1][2];
        for (int i = 0; i < num_commands - 1; i++) {
            if (pipe(pipes[i]) < 0) {
                perror("wish: pipe");
                exit(1);
            }
        }

        pid_t pids[MAX_COMMANDS];
        pid_t pgid = 0;

        for (int c = 0; c < num_commands; c++) {
            pids[c] = fork();

            if (pids[c] < 0) {
                perror("wish: fork");
                exit(1);
            }

            if (pids[c] == 0) {
                
                pid_t mypid = getpid();
                setpgid(mypid, pgid == 0 ? mypid : pgid);
                
                // Wire this stage into the pipeline
                if (c > 0) {
                    dup2(pipes[c - 1][0], STDIN_FILENO);
                }
                if (c < num_commands - 1) {
                    dup2(pipes[c][1], STDOUT_FILENO);
                }

                // Close every pipe fd now that dup2 has made the copies we need
                for (int i = 0; i < num_commands - 1; i++) {
                    close(pipes[i][0]);
                    close(pipes[i][1]);
                }

                // Explicit redirection overrides pipe wiring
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
            }
            
            else {
                if (c == 0) {
                    pgid = pids[0];
                }
                setpgid(pids[c], pgid);
            }
        }

        //parent closes every pipe fd — it needs none of them
        for (int i = 0; i < num_commands - 1; i++) {
            close(pipes[i][0]);
            close(pipes[i][1]);
        }

        //wait for all stages
        if (!background) {
            for (int c = 0; c < num_commands; c++) {
                int status;
                waitpid(pids[c], &status, 0);
            }
        }
        else {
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
                jobs[slot].running = 1;
                strncpy(jobs[slot].command, original_line, MAX_LINE - 1);
                jobs[slot].command[MAX_LINE - 1] = '\0';
                printf("[%d] %d\n", jobs[slot].job_id, jobs[slot].pid);
            }
        }
    }

    return EXIT_SUCCESS;
}
