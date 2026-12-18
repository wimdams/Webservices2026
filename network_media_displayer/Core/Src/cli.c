/*
 * cli.c
 *
 *  Created on: Nov 19, 2026
 *      Author: ThibauV
 */

#include <cli.h>
#include <fs.h>
#include <filesystem.h>

struct tcp_pcb *server;
ip_addr_t serverIp;

#define CLI_BUFFER_SIZE 128
static char cli_buffer[CLI_BUFFER_SIZE];
static uint16_t cli_index = 0;

static bool last_was_carr_return = false;

static const char WELCOME[] =
		"\r\n=== STM32 CLI ===\r\n"
		"Welcome! These are the available commands:\r\n\r\n";

static const char HELP[] =
	    "\r\n--------- These are all the commands that you can use: ---------\r\n"
	    "  help                          Shows this list\r\n"
	    "  text <text>                   Displays text on LCD\r\n"
	    "  color <color>                 Sets background color of the LCD (RGB format)\r\n"
	    "  textColor <color>             Sets the text color of the LCD (RGB format)\r\n"
	    "  listImages (<ext>)            Shows all images OR only the images with the given extension\r\n"
	    "  listAudio                     Shows all available audio files\r\n"
	    "  setImageRaw <name>            Displays the chosen raw image on the LCD\r\n"
	    "  setImageSmiile <name>         Displays the chosen smiile image on the LCD\r\n"
	    "  setImageBliss <name>          Displays the chosen bliss image on the LCD\r\n"
	    "  playAudio <name>              Plays the chosen audio file\r\n"
	    "  exit                          Closes tcp connection\r\n\r\n";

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
	  printf("TCP_CLI Info: cli_send_str: err=%d\r\n", err);
}

static bool cli_cmd_has_arg(struct tcp_pcb *client, const char *cmd, const char *arg){
	if (*arg == '\0'){
		char buf[300];
		snprintf(buf, sizeof(buf), ERROR_NA, cmd);
		cli_send_str(client, buf);
		return false;          // no argument
	}
	return true;               // argument
}

static bool parse_color(const char *arg, Color *out){
	char extra;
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

	printf("TCP_CLI Info: cmd = %s\r\n", cmd);
	printf("TCP_CLI Info: arg = %s\r\n", arg);

	//These commands NEED an argument. No argument? Function will be exited and info will be shown in the cli terminal
	if (strcmp(cmd, "text") == 0 ||
			strcmp(cmd, "color") == 0 ||
			strcmp(cmd, "textColor") == 0 ||
			strcmp(cmd, "setImage") == 0 ||
			strcmp(cmd, "setImageSmiile") == 0 ||
			strcmp(cmd, "setImageBliss") == 0 ||
			strcmp(cmd, "playAudio") == 0) {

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
			cli_send_str(client, "\r\n Usage: color <R> <G> <B> (0-255)\r\n\r\n");
			return false;
		}
		LCD_bg_set_color(bgColor);
	}
	else if (strcmp(command, "textColor") == 0){
		Color textColor;
		if (!parse_color(arg, &textColor)){
			cli_send_str(client, "\r\n Usage: color <R> <G> <B> (0-255)\r\n\r\n");
			return false;
		}
		LCD_txt_set_color(textColor);
	}
	else if (strcmp(command, "listImages") == 0){
	    char pattern[32];

	    // Need an extra arg check because this command does NOT need an arg, it is optional
	    if (*arg == '\0') {
	        snprintf(pattern, sizeof(pattern), "*");   	// Show all files
	    } else {
	    	const char *ext = arg;
	    	if (arg[0] == '.') {						// "smiile" and ".smiile" works here
	    	    ext = arg + 1;
	    	}
	        snprintf(pattern, sizeof(pattern), "*.%s", ext);
	    }

	    file_ID* list = fs_search_files(pattern);
	    if (list == NULL) {
	        cli_send_str(client, "Could not read the filesystem\r\n");
	        return false;
	    }

	    if (list[0] == NULL) {
	    	if (*arg == '\0') {
	    	    cli_send_str(client, "No files in the filesystem\r\n"); 		//Because you check for every file
	    	} else {
	    	    cli_send_str(client, "No files with this extension\r\n");		//Because you only check for a certain extention
	    	}
	        free(list);
	        return false;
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
		file_ID* list = fs_search_files(".mp3");

		if (list[0] == NULL) {
			cli_send_str(client, "No audio files found\r\n");
			free(list);
			return false;
		}
			for (size_t i = 0; list[i] != NULL; i++) {
			const char* name = fs_get_filename(list[i]);
			if (name != NULL) {
				cli_send_str(client, name);
				cli_send_str(client, "\r\n");
			}
		}
		free(list);
	} else if (strcmp(command, "setImage") == 0){
	    const char *ext = strrchr(arg, '.');
	    if (ext != NULL && (strcmp(ext, ".smiile") == 0 || strcmp(ext, ".bliss") == 0)) {			//Any file but smiile and bliss
	        cli_send_str(client, "Use setImageSmiile or setImageBliss for this file type\r\n");
	        return false;
	    }

		file_ID* list = fs_search_files(arg);
		if (list == NULL || list[0] == NULL) {
		    free(list);
		    return false;                       // File not found
		}

		const uint16_t* data = (const uint16_t*)fs_get_file_addr(list[0]);
		uint32_t size = fs_get_filesize(list[0]);
		free(list);

		if (size != (uint32_t)LCD_WIDTH * LCD_HEIGHT * sizeof(uint16_t)) {
		    return false;                       // Wrong size
		}

		lcd_err_t err = LCD_img_display_raw(data, LCD_WIDTH, LCD_HEIGHT);
		if (err == 0){
			cli_send_str(client, "Image set successfully\r\n");
		} else {
			cli_send_str(client, "LCD error\r\n");
		}
	}
	else if (strcmp(command, "setImageSmiile") == 0){
		const char *ext = strrchr(arg, '.');
		if (ext == NULL || strcmp(ext, ".smiile") != 0) {
			cli_send_str(client, "File must have the .smiile extension\r\n");
			return false;
		}

		lcd_err_t err = LCD_smiile_display(arg);
		if (err == 0){
			cli_send_str(client, "Image set successfully \r\n");
		} else {
			cli_send_str(client, "LCD error\r\n");
		}
	}/*
	else if (strcmp(command, "playAudio") == 0){

	}*/
	else if (strcmp(command, "setImageBliss") == 0){
		const char *ext = strrchr(arg, '.');
		if (ext == NULL || strcmp(ext, ".bliss") != 0) {
			cli_send_str(client, "File must have the .bliss extension\r\n");
			return false;
		}
		lcd_err_t err = LCD_bliss_display(arg);
		if (err == 0){
			cli_send_str(client, "Image set successfully\r\n");
		} else {
			cli_send_str(client, "LCD error");
		}
	}
	else if (strcmp(command, "exit") == 0){
		cli_send_str(client, CLOSE);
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
                        printf("TCP_CLI Info: Commando: %s\r\n", cli_buffer);
                        bool tcp_closed = cli_process_command(client, cli_buffer);
                        cli_index = 0;

                        if (tcp_closed) {
                        	tcp_recved(client, p->tot_len);
                        	pbuf_free(p);
                        	tcp_close(client);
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
        printf("TCP_CLI Info: Connection is getting closed by the server\r\n");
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

