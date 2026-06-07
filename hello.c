#include <stdio.h>

int main(int argc,char* argv[]) {
    printf("%d个参数，分别是", argc);
    for(int i = 0; i < argc; i++) {
        printf("%s ", argv[i]);
    }
    printf("\n");
    //printf("Hello from 泰山派!\n");
    return 0;
}
