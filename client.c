#include <stdio.h>
#include <stdlib.h>
#include <arpa/inet.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#define MAP_SIZE 6
#define MAX_PLAYERS 5

#define COL_RESET "\033[0m"
#define COL_ME "\033[1;32m"
#define COL_NEUTRAL "\033[1;30m"
#define COL_SYS "\033[1;33m"

#define COL_P1 "\033[1;31m"
#define COL_P2 "\033[1;36m"
#define COL_P3 "\033[1;35m"
#define COL_P4 "\033[1;34m"
#define COL_P5 "\033[1;37m"

//color matrix
char logged_players[MAX_PLAYERS][32];
int logged_count = 0;
const char* enemy_palette[] = {COL_P1, COL_P2, COL_P3, COL_P4, COL_P5};

int PORT = 3104;

typedef struct{
    char name[32];
    char owner[32];
    int armies;
    int id;
}WorldData;

char default_name[32] = "Player1";//updates on login
WorldData planets[MAP_SIZE];
volatile int running = 1;

void init_worlds()
{
    char *def_names[] = {"Macragge", "Laphis", "Thulium", "Ardium", "Konor", "Calth"};
    for (int i = 0; i<MAP_SIZE; i++)
    {
        planets[i].id = i;
        strcpy(planets[i].name, def_names[i]);
        strcpy(planets[i].owner, "Unassigned");
        planets[i].armies = 0;
    }
}

const char* get_col(char* owner_name)
{   
    if(strcmp(owner_name, default_name) == 0) return COL_ME;
    if(strcmp(owner_name, "Neutral") == 0) return COL_NEUTRAL;
    if(strcmp(owner_name, "-1") == 0) return COL_NEUTRAL;
    if(strcmp(owner_name, "Unknown") == 0) return COL_NEUTRAL;

    for (int i = 0; i<logged_count; i++)
    {
        if(strcmp(logged_players[i], owner_name) ==0)
            return enemy_palette[i%5];
    }

    if(logged_count < MAX_PLAYERS)
    {
        strcpy(logged_players[logged_count], owner_name);
        logged_count++;
        return enemy_palette[(logged_count-1)%5];
    }
    return COL_P5;
}

//rendering

void draw_map()
{
    printf("\n%s======================== STAR CHART ========================%s\n\n", COL_SYS, COL_RESET);
    printf("            %s[%d] %s%s\n", get_col(planets[0].owner), 0, planets[0].name, COL_RESET);
    printf("            (%s: %d)\n", planets[0].owner, planets[0].armies);
    printf("           %s/         \\%s\n", COL_SYS, COL_RESET);
    printf("  %s[%d] %s%s       %s[%d] %s%s\n", 
        get_col(planets[5].owner), 5, planets[5].name, COL_RESET,
        get_col(planets[1].owner), 1, planets[1].name, COL_RESET);
    
    printf("  (%s: %d)       (%s: %d)\n", planets[5].owner, planets[5].armies, planets[1].owner, planets[1].armies);
    printf("     %s|                     |%s\n", COL_SYS, COL_RESET);
    printf("     %s|      THE WARP       |%s\n", COL_SYS, COL_RESET);
    printf("     %s|                     |%s\n", COL_SYS, COL_RESET);
    printf("  %s[%d] %s%s       %s[%d] %s%s\n", 
        get_col(planets[4].owner), 4, planets[4].name, COL_RESET,
        get_col(planets[2].owner), 2, planets[2].name, COL_RESET);

    printf("  (%s: %d)       (%s: %d)\n", planets[4].owner, planets[4].armies, planets[2].owner, planets[2].armies);
    printf("           %s\\         /%s\n", COL_SYS, COL_RESET);
    printf("            %s[%d] %s%s\n", get_col(planets[3].owner), 3, planets[3].name, COL_RESET);
    printf("            (%s: %d)\n", planets[3].owner, planets[3].armies);

    printf("\n%s=============================================================%s\n", COL_SYS, COL_RESET);

    //legenda
    printf("Legend: %sYou %s", COL_ME, COL_RESET);
    for (int i=0;i<logged_count;i++)
    {
        printf("%s%s%s ", enemy_palette[i%5],logged_players[i],COL_RESET);
    }
    printf("%sNEUTRAL%s\n", COL_NEUTRAL, COL_RESET);
}

//parsare harta
void map_parser(char *buffer)
{
    char *line = strtok(buffer, "\n");
    while(line!=NULL)
    {
        int id, army;
        char name[32],owner[32];

        if (strstr(line,"[ID "))
        {
            int items = sscanf(line, "[ID %d] %[^:]: Owner=%[^,], Army=%d",&id, name,owner,&army);

            if (items == 4 && id >= 0 && id <MAP_SIZE)
            {
                strcpy(planets[id].name, name);
                strcpy(planets[id].owner, owner);
                planets[id].armies = army;
            }
        }
        line = strtok(NULL, "\n");
    }
}
void *recv_msg_handler(void *socket_desc)
{
    int sock = *(int*)socket_desc;
    char server_reply[2048];
    int read_size;

    while (running){
        memset(server_reply, 0, 2048);
        read_size = recv(sock, server_reply, 2048-1, 0);

        if(read_size > 0){
            server_reply[read_size]= '\0';

            if (strstr(server_reply, "--- MAP"))
            {
                char temp_buf[4096];
                strcpy(temp_buf, server_reply);
                map_parser(temp_buf);

                //map drawing

                printf("\r\033[K");
                draw_map();

                printf("> ");
                fflush(stdout);
            }
            else
            {
                printf("\r\033[K");
                printf("%s", server_reply);
                if(server_reply[strlen(server_reply)-1] != '\n')
                printf("\n");
                printf("> ");
                fflush(stdout);
            }
        }
        else if(read_size == 0){
            printf("\r\033[KServer shut down.\n");
            running = 0;
            exit(0);
        }
        else break;
    }
    return NULL;
}
int main(int argc, char *argv[])
{
    int sock;
    struct sockaddr_in server;
    char message[1024], server_reply[1024];
    pthread_t recv_thread;

    init_worlds();

    //creez socket
    sock = socket(AF_INET, SOCK_STREAM, 0);
    if(sock == -1){
        printf("could not create socket\n");
        return 1;
    }

    server.sin_family = AF_INET;
    server.sin_port = htons(PORT);
    server.sin_addr.s_addr = inet_addr("127.0.0.1");

    // conectare 
    if (connect(sock, (struct sockaddr *)&server, sizeof(server)) < 0)
    {
        perror("connection failed\n");
        return 1;
    }

    if (pthread_create(&recv_thread, NULL, recv_msg_handler, (void*)&sock) < 0)
    {
        perror("listener thread not created\n");
        return 1;
    }

    //comms loop ptr comunicare cu serverul
    while(running)
    {
        memset(message, 0, 1024);
        if(fgets(message, 1024, stdin) == NULL) break;
        message[strcspn(message, "\n")] = 0;
        
        if (strncmp(message, "login ", 6) ==0)
        {
            strncpy(default_name, message +6,31);
        }
        if (strncmp(message, "quit", 4) == 0)
        {
            running = 0;
            send(sock, message, strlen(message), 0);
            break;
        }

        if (strlen(message) > 0)
        {
            if(send(sock, message, strlen(message), 0) < 0)
            {   
                puts("send failed\n");
                break;
            }
        }
    }
    close(sock);
    return 0;
}