//
//  main.c
//  wish
//
//  Created by Jinil Desai on 2026-09-19.
//
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/wait.h>

#define MAX_LINE 1024
#define MAX_ARGS 64

int main(void) {
    char line[MAX_LINE];
    char *args[MAX_ARGS];
    char *input_file;
    char *output_file;
    int append_mode;
    
    //main loop structure for prompt
    while(1){
        printf("wish> ");
        fflush(stdout);
        
        if(fgets(line, MAX_LINE, stdin) == NULL){
            printf("\n");
            break;
        }
        
        
        //tokenisation mechanism
        int argc = 0;
        char *token = strtok(line, " \t\n");
        while (token != NULL && argc < MAX_ARGS - 1) {
            args[argc++] = token;
            token = strtok(NULL, " \t\n");
        }
        
        args[argc] = NULL; //NULL terminator for execvp()
        
        //incase argc is zero (empty string)
        if(argc == 0){
            continue;
        }
        
        int new_argc = 0;
        char *clean_args[MAX_ARGS];
        input_file = NULL;
        output_file = NULL;
        append_mode = 0;
        
        //check for redirection
        for (int i = 0; i < argc; i++) {
            if(strcmp(args[i], ">") == 0){
                i++;
                if (i < argc) {
                    output_file = args[i];
                    append_mode = 0;
                }
            }
            else if (strcmp(args[i], ">>") == 0){
                i++;
                if (i < argc){
                    output_file = args[i];
                    append_mode = 1;
                }
            }
            else if (strcmp(args[i], "<") == 0){
                i++;
                if (i < argc){
                    input_file = args[i];
                }
            }
            else {
                clean_args[new_argc++] = args[i];
            }
        }
        
        clean_args[new_argc] = NULL;
        
        
        //if input is "exit"
        if (strcmp(clean_args[0], "exit") == 0) {
            exit(0);
        }
        
        //if input is "cd"
        else if (strcmp(clean_args[0], "cd") == 0){
            if (new_argc < 2) {
                fprintf(stderr, "wish: missing directory name\n");
            }
            else if (chdir(clean_args[1]) != 0){
                perror("wish: cd");
            }
            continue;
            
        }
        
        //if input is "pwd"
        else if (strcmp(args[0], "pwd") == 0){
            int saved_output = -1;
            if (output_file != NULL) {
                saved_output = dup(STDOUT_FILENO);
                int fd = open(output_file, O_WRONLY | O_CREAT | (append_mode ? O_APPEND : O_TRUNC), 0777);
                if (fd < 0) {
                    perror("couldn't open file.");
                    exit(1);
                }
                dup2(fd, STDOUT_FILENO);
                close(fd);
                
            }
            char cwd[1024];
            if (getcwd(cwd, sizeof(cwd)) != NULL) {
                printf("%s\n", cwd);
            }
            
            if (saved_output != -1){
                fflush(stdout);
                dup2(saved_output, STDOUT_FILENO);
                close(saved_output);
            }
            continue;
        }
        
        pid_t pid = fork();
        
        //fork failure
        if (pid < 0) {
            printf("fork failed :(");
            continue;
        }
        
        //in the child process
        else if (pid == 0) {
            
            if (input_file != NULL) {
                int fd = open(input_file, O_RDONLY);
                if (fd < 0) {
                    perror("wish: input redirection");
                    exit(EXIT_FAILURE);
                }
                dup2(fd, STDIN_FILENO);
                close(fd);
            }
            
            if (output_file != NULL) {
                int fd = open(output_file, O_WRONLY | O_CREAT | (append_mode ? O_APPEND : O_TRUNC), 0777);
                if (fd < 0) {
                    perror("couldn't open file.");
                    exit(1);
                }
                dup2(fd, STDOUT_FILENO);
                close(fd);
            }
            execvp(clean_args[0], clean_args);
            
            //if execvp fails.
            fprintf(stderr, "wish: command %s not found. pls get better at this.\n", args[0]);
            exit(1);
        }
        
        //in the parent process
        else {
            int status;
            waitpid(pid, &status, 0);
        }
    }
    
    return EXIT_SUCCESS;
}
