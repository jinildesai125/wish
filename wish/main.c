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
#include <sys/wait.h>

#define MAX_LINE 1024
#define MAX_ARGS 64

int main(void) {
    char line[MAX_ARGS];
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
        
        //if input is "exit"
        if (strcmp(args[0], "exit") == 0) {
            exit(0);
        }
        else if (strcmp(args[0], "cd") == 0){
            if (argc < 2) {
                fprintf(stderr, "wish: missing directory name\n");
            }
            else if (chdir(args[1]) != 0){
                perror("wish: cd");
            }
            continue;
            
        }
        
        else if (strcmp(args[0], "pwd") == 0){
            char cwd[1024];
            if (getcwd(cwd, sizeof(cwd)) != NULL) {
                printf("%s\n", cwd);
            }
            else {
                printf("wish: pwd");
            }
            continue;
        }
        
        pid_t pid = fork();
        
        if (pid < 0) {
            printf("fork failed :(");
            continue;
        }
        
        else if (pid == 0) {
            execvp(args[0], args);
            
            fprintf(stderr, "wish: command %s not found. pls get better at this.\ncd", args[0]);
        }
        
        else {
            int status;
            waitpid(pid, &status, 0);
        }
    }
    
    return EXIT_SUCCESS;
}
