#include <stdio.h>
#include <stdlib.h>
#include <arpa/inet.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <time.h>

#define MAP_SIZE 6
#define MAX_PLAYERS 5

int PORT = 8888;
int CONF_MAX_GAMES = 0;
int CONF_MAX_ATK = 0;
int CONF_BOT_MOVE_DELAY = 0;
int CONF_MAX_ARMIES = 0;

typedef struct {
    char name[32];
    int owner_id; 
    int armies;
} Territory;

typedef struct {
    int socket;
    char name[32];
    int is_active;
    int is_bot;
    int id_in_game;
} Player;

typedef struct {
    int id;
    int status; 
    int player_count;
    int current_turn; 
    int current_atk;
    Player players[MAX_PLAYERS]; 
    Territory map[MAP_SIZE];
    pthread_mutex_t game_mutex; 
} Game;

Game *games;

int adjacency[MAP_SIZE][MAP_SIZE]={
    {0,1,1,1,1,1},  //mcg
    {1,0,1,1,1,1},  //lph
    {1,1,0,1,1,1},  //nth
    {1,1,1,0,1,1},  //ard
    {1,1,1,1,0,1},  //kon
    {1,1,1,1,1,0}   //cal
};

void load_cfg() {
    FILE *cfg = fopen("risk.conf", "r");
    if (cfg == NULL) {
        printf("[WARN] risk.conf not found, using default PORT %d, and other variables.\n", PORT);
        return;
    }
    char line[256];
    while(fgets(line,sizeof(line), cfg)) {
        if(strncmp(line, "PORT=", 5) == 0) {
            PORT = atoi(line + 5);
        }
        if(strncmp(line, "MAX_GAMES=", 10) == 0) {
            CONF_MAX_GAMES = atoi(line + 10);
        }
        if(strncmp(line,"MAX_ATK=", 8) == 0) {
            CONF_MAX_ATK = atoi(line+8);
        }
        if(strncmp(line, "BOT_MOVE_DELAY=", 15) == 0) {
            CONF_BOT_MOVE_DELAY = atoi(line + 15);
        }
        if(strncmp(line, "MAX_ARMIES=", 11) == 0) {
            CONF_MAX_ARMIES = atoi(line + 11);
        }
    }
    fclose(cfg);
    printf("cfg loaded, server online on port %d\n", PORT);
}

void create_game() {
    for(int i=0; i < CONF_MAX_GAMES; i++) {
        games[i].id = i;
        games[i].status = 0;
        games[i].player_count = 0;
        pthread_mutex_init(&games[i].game_mutex, NULL);

        strcpy(games[i].map[0].name, "Macragge");
        strcpy(games[i].map[1].name, "Laphis");
        strcpy(games[i].map[2].name, "Thulium");
        strcpy(games[i].map[3].name, "Ardium");
        strcpy(games[i].map[4].name, "Konor");
        strcpy(games[i].map[5].name, "Calth");

        for(int t=0; t<MAP_SIZE; t++) {
            games[i].map[t].owner_id = -1; 
            games[i].map[t].armies = 2; 
        }
    }
}

int roll(unsigned int *seed){
    return (rand_r(seed) % 6) + 1;
}

void broadcast(Game *g, char *message)
{
    for (int i = 0; i < g->player_count; i++){
        if (g->players[i].is_active && !g->players[i].is_bot && g->players[i].socket > 0)
        {
            char bcast_msg[2048];
            snprintf(bcast_msg, 2048, "[Game Info] %s\n", message);
            write(g->players[i].socket, bcast_msg, strlen(bcast_msg));
        }
    }
}

void exec_bot_turn(Game *g, int bot_id)
{   
    char bcast[512];
    snprintf(bcast, 512, "Bot is making a move...", g->players[bot_id].name);
    broadcast(g, bcast);

    sleep(CONF_BOT_MOVE_DELAY);

    unsigned int bot_seed = time(NULL) + bot_id;

    int actions = 0;
    int max_actions = CONF_MAX_ATK;

    while(actions < max_actions)
    {
        int attacked = 0;

        for (int from = 0; from<MAP_SIZE; from++)
        {
            if(g->map[from].owner_id == bot_id && g->map[from].armies > 1)
            {
                for (int to = 0; to<MAP_SIZE; to++)
                {
                    if (adjacency[from][to] == 1 && g->map[to].owner_id != bot_id)
                    {
                        int d_atk = roll(&bot_seed);
                        int d_def = roll(&bot_seed);

                        sprintf(bcast, "Bot %s attacks %s -> %s (%d vs %d)", g->players[bot_id].name, g->map[from].name, g->map[to].name, d_atk, d_def);
                        broadcast(g, bcast);

                        if (d_atk > d_def){
                            g->map[to].armies--;
                            if(g->map[to].armies == 0)
                            {
                                //conq
                                g->map[to].owner_id=bot_id;
                                g->map[to].armies = 1;
                                g->map[from].armies--;
                                sprintf(bcast, "Bot %s conquered %s!", g->players[bot_id].name, g->map[to].name);
                                broadcast(g, bcast);
                            }
                        } else{
                            g->map[from].armies--;
                        }
                        attacked = 1;
                        sleep(CONF_BOT_MOVE_DELAY);
                        break;
                    }
                }
            }
            if (attacked) break;
        }
        if (!attacked) break;
        actions ++;
    }
    sprintf(bcast, "Bot %s finished turn.\n", g->players[bot_id].name);
    broadcast(g, bcast);
}

void start_game(int game_idx) {
    Game *g = &games[game_idx];
    g->status = 2; 
    g->current_turn = 0;
    g->current_atk = 0;

    // distribuire armate in cerc
    for(int i=0; i<MAP_SIZE; i++) {
        int owner = i % g->player_count;
        g->map[i].owner_id = owner;
        g->map[i].armies = CONF_MAX_ARMIES;
    }
    printf("[Game %d] started! Map created and distributed.\n", game_idx);
}

void win_cond(Game *g)
{
    int territories[MAX_PLAYERS] = {0};
    int armies[MAX_PLAYERS] = {0};

    for (int i=0; i < MAP_SIZE; i++)
    {
        int owner = g->map[i].owner_id;
        if (owner!=-1 && owner < MAX_PLAYERS)
        {
            territories[owner]++;
            armies[owner] += g->map[i].armies;
        }
    }

    int winner_id = -1;
    int max_terr = -1;
    int max_armies = -1;

    //caut castigator intre playeri

    for (int i=0; i < g->player_count; i++)
    {
        if (!g->players[i].is_active) continue;

        if (territories[i] > max_terr)
        {
            winner_id = i;
            max_terr = territories[i];
            max_armies = armies[i];
        }

        else if(territories[i] == max_terr){
            if(armies[i] > max_armies)
            {
                winner_id = i;
                max_terr = territories[i];
                max_armies = armies[i];
            }
        }
    }

    char msg[1024];
    if(winner_id != -1)
    {
        sprintf(msg, "\n%s is the winner!\nStats:\nTerritories: %d\nArmies: %d\n", g->players[winner_id].name, max_terr, max_armies);
    } else {
        sprintf(msg, "\nGame over! %d-way draw!", g->player_count);
    }
    broadcast(g, msg);
    g->status = 0;
}

void *gest_client(void *sock_desc) {
    int sock = *(int*)sock_desc;
    free(sock_desc);

    char buffer[1024];
    char response[2048];
    int read_size;

    int current_game_idx = -1;
    int player_id = -1;
    char my_name[32] = "Mihnea";

    unsigned int seed = time(NULL) ^ (unsigned int)pthread_self();

    char *smsg = "Connected to RISK!\nCommands:\n -login <name>\n -create\n -join <id>\n -start\n -map\n -atk <from> <to>\n -pass\n -quit\n";
    write(sock, smsg, strlen(smsg));

    while(1) {
        memset(buffer, 0, 1024);
        read_size = recv(sock, buffer, 1024, 0);

        if(read_size > 0) {
            buffer[strcspn(buffer,"\n")] = 0;
            buffer[strcspn(buffer,"\r")] = 0;

            printf("[client %d] Command: %s\n", sock, buffer);
            memset(response, 0, 2048);


            if(strncmp(buffer, "login ", 6) == 0) {
                if(strlen(buffer) <= 7){
                    snprintf(response, 2048, "Name too short!\n");
                } else {
                strncpy(my_name, buffer+6, 31);
                snprintf(response, 2048, "Welcome, %s!\n", my_name);
                }
            }
            else if(strcmp(buffer, "create") == 0) {
                int found = -1;
                for (int i=0; i<CONF_MAX_GAMES; i++) {
                    pthread_mutex_lock(&games[i].game_mutex);
                    if (games[i].status == 0) {
                        games[i].status = 1; 
                        games[i].players[0].socket = sock;
                        strcpy(games[i].players[0].name, my_name);
                        games[i].players[0].id_in_game = 0;
                        games[i].players[0].is_active = 1;
                        games[i].players[0].is_bot = 0;
                        games[i].player_count = 1;
                        
                        current_game_idx = i;
                        player_id = 0;
                        found = i;
                        
                        pthread_mutex_unlock(&games[i].game_mutex);
                        break; 
                    }
                    pthread_mutex_unlock(&games[i].game_mutex);
                }
                if(found != -1) snprintf(response, 2048, "Created game, ID: %d\n", found);
                else snprintf(response, 2048, "The server is full.\n");
            }
            else if (strncmp(buffer, "join ", 5) == 0) {
                int gid = atoi(buffer + 5); 
                if (gid < 0 || gid >= CONF_MAX_GAMES) {
                    snprintf(response, 2048, "Invalid game ID\n");
                } else {
                    pthread_mutex_lock(&games[gid].game_mutex);

                    int joined_check = 0;
                    for (int i = 0; i<games[gid].player_count; i++)
                    {
                        if(games[gid].players[i].socket == sock){
                            joined_check = 1;
                            break;
                        }
                    }

                    if(joined_check){
                        snprintf(response, 2048, "You are already in game %d!\n", gid);
                    }
                    else if(games[gid].status == 1 && games[gid].player_count < MAX_PLAYERS) {
                        int pid = games[gid].player_count;
                        games[gid].players[pid].socket = sock;
                        strcpy(games[gid].players[pid].name, my_name);
                        games[gid].players[pid].id_in_game = pid;
                        games[gid].players[pid].is_active = 1;
                        games[gid].players[pid].is_bot = 0;
                        games[gid].player_count++;

                        current_game_idx = gid;
                        player_id = pid;
                        snprintf(response, 2048, "Joined Game %d as Player %d\n", gid, pid);
                    } else {
                        snprintf(response, 2048, "Game full, running or invalid.\n");
                    }
                    pthread_mutex_unlock(&games[gid].game_mutex);
                }
            }
            else if(strcmp(buffer, "start") == 0) {
                if(current_game_idx == -1) {
                    snprintf(response, 2048, "Not in a game!\n");
                } else {
                    pthread_mutex_lock(&games[current_game_idx].game_mutex);
                    if(games[current_game_idx].player_count >= 2) { 
                        start_game(current_game_idx);
                        snprintf(response, 2048, "Game started! Use 'map' to see status.\n");
                    } else {
                        snprintf(response, 2048, "Need at least 2 players to start.\n");
                    }
                    pthread_mutex_unlock(&games[current_game_idx].game_mutex);
                }
            }
            else if(strcmp(buffer, "map") == 0) {
                if (current_game_idx == -1) {
                    snprintf(response, 2048, "Not in a game!\n");
                } else {
                    Game *g = &games[current_game_idx];
                    pthread_mutex_lock(&g->game_mutex);
                    
                    char current_name[32] = "Unknown";
                    if(g->player_count > 0) {
                        strcpy(current_name, g->players[g->current_turn].name);
                        if (g->players[g->current_turn].is_bot)
                        strcat(current_name, " BOT");
                    }
                    sprintf(response, "--- MAP (Turn: %s) ---\n", current_name);
                    for(int i=0; i<MAP_SIZE; i++) {
                        char line[100];
                        char owner_name[32] = "Neutral";
                        if(g->map[i].owner_id != -1) 
                            strcpy(owner_name, g->players[g->map[i].owner_id].name);
                        
                        snprintf(line, 100, "[ID %d] %s: Owner=%s, Army=%d\n", i, g->map[i].name, owner_name, g->map[i].armies);
                        strcat(response, line);
                    }
                    pthread_mutex_unlock(&g->game_mutex);
                }
            }
            else if(strncmp(buffer, "atk ", 4) == 0) {

                int from, to;

                if(sscanf(buffer + 4, "%d %d", &from, &to) != 2) {
                    strcpy(response, "Usage: atk <from_id> <to_id>\n");
                }
                else if(current_game_idx == -1) {
                    snprintf(response, 2048, "Join a game first!\n");
                } else {
                    Game *g = &games[current_game_idx];
                    pthread_mutex_lock(&g->game_mutex);

                    if(g->status != 2) strcpy(response, "Game not running\n");
                    else if(g->current_turn != player_id) strcpy(response, "Not your turn!\n");
                    else if(from < 0 || from >= MAP_SIZE || to < 0 || to >= MAP_SIZE) strcpy(response, "Invalid map IDs\n");
                    else if(g->map[from].owner_id != player_id) strcpy(response, "Not your land!\n");
                    else if(g->map[to].owner_id == player_id) strcpy(response, "Cannot attack yourself!\n");
                    else if(adjacency[from][to] == 0) strcpy(response, "Territories not adjacent.\n"); 
                    else if(g->map[from].armies < 2) strcpy(response, "Not enough armies (need > 1).\n");
                    else if(g->current_atk >= CONF_MAX_ATK) strcpy(response, "Maximum number of moves reached for this turn, please pass.\n");
                    else {

                        g->current_atk++;
                        int dice_atk = roll(&seed);
                        int dice_def = roll(&seed);
                        char result[256];

                        if(dice_atk > dice_def) {
                            g->map[to].armies--;
                            sprintf(result, "%s attacked %s -> %s (WIN %d vs %d). Defender lost 1 army.\n",g->players[player_id].name, g->map[from].name, g->map[to].name, dice_atk, dice_def);
                            
                            if(g->map[to].armies == 0) {
                                g->map[to].owner_id = player_id;
                                g->map[to].armies = 1; // Mutam 1 armata
                                g->map[from].armies--;
                                strcat(result, "CONQUERED!\n");
                            }

                            int ot_count = 0;
                            for (int k=0; k<MAP_SIZE; k++)
                            {
                                if(g->map[k].owner_id == player_id) ot_count++;
                            }

                            if (ot_count == MAP_SIZE)
                            {
                                strcat(result, "\nTOTAL VICTORY! You Win!\n");
                                broadcast(g, result);
                                win_cond(g);
                                pthread_mutex_unlock(&g->game_mutex);
                                continue;
                            }
                        } else {
                            // egal sau def > atk, atk pierde
                            g->map[from].armies--;
                            sprintf(result, "%s attacked %s -> %s (LOSS %d vs %d). Attacker lost 1 army.\n", g->players[player_id].name, g->map[from].name, g->map[to].name, dice_atk, dice_def);
                        }
                        char limit_info[64];
                        snprintf(limit_info, 64, " (%d/%d attacks used)", g->current_atk, CONF_MAX_ATK);
                        strcat (result, limit_info);
                        broadcast(g, result);
                    }
                    
                    pthread_mutex_unlock(&g->game_mutex);
                }
            }
            else if (strcmp(buffer, "pass") == 0) {
                if(current_game_idx != -1) {
                    Game *g = &games[current_game_idx];
                    pthread_mutex_lock(&g->game_mutex);
                    if(g->status != 2){
                        strcpy(response, "Game is not running, use start to start.\n");
                    }
                    else if(g->current_turn == player_id) {
                        g->current_turn = (g->current_turn + 1) % g->player_count;
                        g->current_atk = 0;
                        char bcast[256];
                        snprintf(bcast, 256, "%s passed the turn.\n", g->players[player_id].name);
                        broadcast(g, bcast);
                        while (g->players[g->current_turn].is_bot)
                        {
                            exec_bot_turn(g,g->current_turn);
                            g->current_turn = (g->current_turn + 1) % g->player_count;
                            g->current_atk = 0;
                        }
                        snprintf(bcast, 256, "It's %s's turn.\n", g->players[g->current_turn].name);
                        broadcast(g, bcast);
                        response[0] = '\0';
                    } else {
                        strcpy(response, "Not your turn.\n");
                    }
                    pthread_mutex_unlock(&g->game_mutex);
                } else {
                     strcpy(response, "Not in a game.\n");
                }
            }
            else if (strcmp(buffer, "quit") == 0) {
                printf("[client %d] disconnected via QUIT\n", sock);
                break;
            }
            else if (strcmp(buffer, "stop") == 0)
            {
                if (current_game_idx != -1)
                {
                    Game *g = &games[current_game_idx];
                    pthread_mutex_lock(&g->game_mutex);

                    if(g->status == 2){
                        char bcast[256];
                        snprintf(bcast, 256, "%s stopped the game. Calculating winner...", g->players[player_id].name);
                        sleep(2);
                        broadcast(g, bcast);
                        win_cond(g);
                    } else {
                        strcpy(response, "Game is not running.\n");
                    }pthread_mutex_unlock(&g->game_mutex);
                }
                else{
                    strcpy(response, "Not in a game!\n");
                }
            }
            else {
                snprintf(response, 2048, "Unknown command\n");
            }
            write(sock, response, strlen(response));
        }
        else {
            //force quit, bot takes over
            if (read_size == 0) {
                printf("[client %d] quit unexpectedly.\n", sock);
                if(current_game_idx != -1 && player_id != -1) {
                    pthread_mutex_lock(&games[current_game_idx].game_mutex);
                    Game *g = &games[current_game_idx];

                    g->players[player_id].is_bot = 1;
                    g->players[player_id].socket = -1;
                    char oldname[32];

                    strcpy(oldname, g->players[player_id].name);
                    snprintf(g->players[player_id].name, 32 ,"BOT_%s", oldname);

                    printf("Player %d replaced by bot.\n", player_id);

                    if(g->current_turn == player_id)
                    {
                        printf("Bot takes over turn now.\n");
                        exec_bot_turn(g, player_id);
                        g->current_turn = (g->current_turn + 1) % g->player_count;

                        while(g->players[g->current_turn].is_bot){
                            exec_bot_turn(g, g->current_turn);
                            g->current_turn = (g->current_turn + 1) % g->player_count;
                        }
                    }
                    pthread_mutex_unlock(&games[current_game_idx].game_mutex);
                }
            } else {
                perror("recv failed");
            }
            break;
        }
    }
    close(sock);
    return NULL;
}

int main(int argc, char *argv[]) {   
    srand(time(NULL));
    load_cfg();

    games = (Game*)malloc(CONF_MAX_GAMES*sizeof(Game));

    if (games == NULL)
    {
        perror("eroare alocare memorie");
        return 1;
    }
    create_game();


    int server_fd, cli_sock, *new_sock;
    struct sockaddr_in server, client;

    server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if(server_fd == -1) {
        printf("socket creation failed\n");
        return 1;
    }

    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    server.sin_family = AF_INET;
    server.sin_port = htons(PORT);
    server.sin_addr.s_addr = INADDR_ANY;

    if(bind(server_fd, (struct sockaddr * )&server, sizeof(server)) < 0) {
        perror("bind error");
        return 1;
    }

    listen(server_fd, 5);
    printf("Server waiting for connections on port %d...\n", PORT);

    int c = sizeof(struct sockaddr_in);

    while ((cli_sock = accept(server_fd, (struct sockaddr *)&client, (socklen_t*)&c))) {
        printf("Connection accepted\n");

        pthread_t interceptor;
        new_sock = malloc(sizeof(int));
        *new_sock = cli_sock;

        if(pthread_create(&interceptor, NULL, gest_client, (void*) new_sock) < 0) {
            perror("thread not created");
            free(new_sock); 
            return 1;
        }
        pthread_detach(interceptor);
    }

    if(cli_sock < 0) {
        perror("accept failure");
        return 1;
    }
    return 0;
}