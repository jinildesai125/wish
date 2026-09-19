//
//  main.c
//  wish
//
//  Created by Jinil Desai on 2026-09-19.
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_LINE 1024
#define MAX_ARGS 64

int main(void) {
    char line[MAX_ARGS];
    char *args[MAX_ARGS];
    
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
        
        printf("The shell read %d tokens\n", argc);
        for (int i = 0; i < argc; i++){
            printf("%s ", args[i]);
        }
        printf("\n");
    }
    
    return EXIT_SUCCESS;
}
