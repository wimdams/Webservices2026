/*
 * cli.c
 *
 *  Created on: Nov 19, 2026
 *      Author: Admin User
 */

#include <cli.h>


struct tcp_pcb *server;
ip_addr_t serverIp;

#define RGBA 0

#define CLI_BUFFER_SIZE 128
static char cli_buffer[CLI_BUFFER_SIZE];
static uint16_t cli_index = 0;

static bool last_was_carr_return = false;

static const char WELCOME[] =
		"\r\n=== STM32 CLI ===\r\n"
		"Welcome! These are the available commands:\r\n\r\n";

static const char HELP[] =
		"  \r\n--------- These are all the commands that you can use: ---------\r\n"
		"  help                 Shows this list\r\n"
		"  text <text>          Displays text on LCD\r\n"
		"  color <color>        Sets background color of the LCD (RGBA format)\r\n"
		"  textColor <color>    Sets the text color of the LCD (RGBA format)\r\n"
		"  listImages           Shows all available images\r\n"
		"  listAudio            Shows all available audio files\r\n"
		"  setImage <name>      Displays the choosen image on the LCD\r\n"
		"  playAudio <name>     Plays the choosen audio file\r\n"
		"  exit                 Closes tcp connection\r\n\r\n";

static const char CLOSE[] =
		"\r\n ------- This connection is closed ------- \r\n";

static const char ERROR_NEC[] =
		"\r\n This command does not exist.\r\n";

static const char ERROR_NA[] =
	    "\r\nThe command '%s' needs an argument.\r\n"
	    "Use the command 'help' to see all available commands with their arguments.\r\n\r\n";

static const char PROMPT[] = "> ";

static void cli_send_str(struct tcp_pcb *client, const char *s) {
	err_t err = tcp_write(client, s, strlen(s), TCP_WRITE_FLAG_COPY);
	  if (err == ERR_OK) {
	    err = tcp_output(client);
	  }
	  printf("cli_send_str: err=%d\r\n", err);
}

static bool cli_cmd_has_arg(struct tcp_pcb *client, const char *cmd, const char *arg){
	if (*arg == '\0'){
		char buf[200];
		snprintf(buf, sizeof(buf), ERROR_NA, cmd);
		cli_send_str(client, buf);
		return false;          // no argument
	}
	return true;               // argument
}

static bool parse_color(const char *arg, Color *out){
	char extra;
#if RGBA
	unsigned int r, g, b, a;

	if (sscanf(arg, "%u %u %u %u %c", &r, &g, &b, &a, &extra) != 4){
		return false;
	}
	if (r > 255 || g > 255 || b > 255 || a > 255){
		return false;
	}

	out->r = r;
	out->g = g;
	out->b = b;
	out->a = a;

#else
	unsigned int r, g, b;

	if (sscanf(arg, "%u %u %u %c", &r, &g, &b, &extra) != 3){
		return false;
	}
	if (r > 255 || g > 255 || b > 255){
		return false;
	}

	out->r = r;
	out->g = g;
	out->b = b;
	return true;
#endif
}

static bool cli_process_command(struct tcp_pcb *client, char *command){

	char *cmd = command;
	char *arg = strchr(command, ' ');

	if (arg != NULL){
		*arg = '\0';
		arg++;
		while (*arg == ' ') arg++;
	} else {
		arg = "";
	}

	printf("cmd = %s\r\n", cmd);
	printf("arg = %s\r\n", arg);

	if (strcmp(cmd, "text") == 0 || strcmp(cmd, "color") == 0 || strcmp(cmd, "textColor") == 0 || strcmp(cmd, "setImage") == 0 || strcmp(cmd, "playAudio") == 0) {
		if (!cli_cmd_has_arg(client, cmd, arg)){
			return false;
		}
	}

	if (strcmp(command, "help") == 0){
		cli_send_str(client, HELP);
	}
	else if (strcmp(command, "text") == 0){
		LCD_txt_display(arg);
	}
	else if (strcmp(command, "color") == 0){
		Color bgColor;
		if (!parse_color(arg, &bgColor)){
			#if RGBA
				cli_send_str(client, "\r\n Usage: color <R> <G> <B> <A> (0-255)\r\n\r\n");
			#else
				cli_send_str(client, "\r\n Usage: color <R> <G> <B> (0-255)\r\n\r\n");
			#endif
			return false;
		}
		LCD_bg_set_color(bgColor);
	}
	else if (strcmp(command, "textColor") == 0){
		Color textColor;
		if (!parse_color(arg, &textColor)){
			#if RGBA
				cli_send_str(client, "\r\n Usage: color <R> <G> <B> <A> (0-255)\r\n\r\n");
			#else
				cli_send_str(client, "\r\n Usage: color <R> <G> <B> (0-255)\r\n\r\n");
			#endif
			return false;
		}
		LCD_txt_set_color(textColor);
	}/*
	else if (strcmp(command, "listImages") == 0){
		file_ID* list = fs_search_files(*.png);

		if (list[0] == NULL) {
        	cli_send_str(client, "Geen bestanden met die extensie\r\n");
        	free(list);
        	return;
    	}

    	for (size_t i = 0; list[i] != NULL; i++) {
        	const char* name = fs_get_filename(list[i]);
        	if (name != NULL) {
            	cli_send_str(client, name);
            	cli_send_str(client, "\r\n");
        	}
    	}

    	free(list);
	}
	else if (strcmp(command, "listAudio") == 0) {
		file_ID* list = fs_search_files(*.mp3);

		if (list[0] == NULL) {
        	cli_send_str(client, "Geen bestanden met die extensie\r\n");
        	free(list);
        	return;
    	}

    	for (size_t i = 0; list[i] != NULL; i++) {
        	const char* name = fs_get_filename(list[i]);
        	if (name != NULL) {
            	cli_send_str(client, name);
            	cli_send_str(client, "\r\n");
        	}
    	}

    	free(list);
	}
	else if (strcmp(command, "setImage") == 0){
		LCD_img_display_raw(arg, LCD_WIDTH, LCD_HEIGHT);
	}
	else if (strcmp(command, "playAudio") == 0){

	}*/
	else if (strcmp(command, "exit") == 0){
		cli_send_str(client, CLOSE);
		tcp_close(client);
		return true;
	} else {
		cli_send_str(client, ERROR_NEC);
		cli_send_str(client, HELP);
	}
	return false;
}

err_t cli_callback_recv(void *arg, struct tcp_pcb *client, struct pbuf *p, err_t err) {
    if (p != NULL) {
        struct pbuf *q = p;
        while (q != NULL) {
            char *data = (char *)q->payload;
            for (uint16_t i = 0; i < q->len; i++) {
                char c = data[i];
                if (c == '\r' || c == '\n') {
                	if (c == '\n' && last_was_carr_return) {
                		last_was_carr_return = false;
                	        continue;
                	    }
                	last_was_carr_return = (c == '\r');
                    if (cli_index > 0) {
                        cli_buffer[cli_index] = '\0';
                        printf("Commando: %s\r\n", cli_buffer);
                        bool tcp_closed = cli_process_command(client, cli_buffer);
                        cli_index = 0;

                        if (tcp_closed) {
                        	tcp_recved(client, p->tot_len);
                        	pbuf_free(p);
                        	return ERR_OK;
                        }
                    }
                    cli_send_str(client, PROMPT);
                } else  {
                	last_was_carr_return = false;
                	if (cli_index < CLI_BUFFER_SIZE - 1) {
                    	cli_buffer[cli_index++] = c;
                	}
                }
            }
            q = q->next;
        }
        tcp_recved(client, p->tot_len);
        pbuf_free(p);
    } else {
        printf("Connection is getting closed by the server\r\n");
        tcp_close(client);
    }
    return ERR_OK;
}

static err_t cli_accept(void *arg, struct tcp_pcb *client, err_t err) {
  tcp_recv(client, cli_callback_recv);
  cli_send_str(client, WELCOME);
  cli_send_str(client, HELP);
  cli_send_str(client, PROMPT);
  return ERR_OK;
}

void cli_init() {
	server = tcp_new();
	IP4_ADDR(&serverIp, 192,168,69,10);
	tcp_bind(server, &serverIp, CLI_PORT);
	server = tcp_listen(server);
	tcp_accept(server, cli_accept);
}

