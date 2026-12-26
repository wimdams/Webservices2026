/*
 * modbus.c
 *
 * Author: Lars Vanden Broeck
 *
 * Modbus TCP server for the Network Media Displayer project.
 * The server receives requests using function code 0x10 to write
 * multiple registers.
 *
 * The registers are used to set the background color, text color,
 * image and text. The LCD API and filesystem API are used to
 * perform these actions.
 *
 * The audio number can be received, but audio playback is not
 * implemented because the audio API is not available.
 */

// Custom header file for initializing the Modbus server
#include "modbus.h"
// LwIP TCP API for PCB allocation, binding, and connection handling
#include "tcp.h"
// Standard C I/O library for printf
#include <stdio.h>
// Standard C library for fixed-width integer types (uint8_t, uint16_t, etc.)
#include <stdint.h>
// Standard library for free() after calling fs_search_files()
#include <stdlib.h>
// String utilities for strrchr() and strcmp()
#include <string.h>
// Dmytro's LCD API
#include "lcd.h"
// Marceline's Filesystem API
#include "filesystem.h"


// Static array for Modbus holding registers 1 to 208 (index 0 is left unused so register addresses map 1:1)
static uint16_t modbus_regs[209];

// Internal helper function to construct and transmit a 9-byte Modbus TCP exception response
static void modbus_send_exception(struct tcp_pcb *tpcb, uint8_t *rx_buf, uint8_t exc_code) {
	// Exception frame is always 9 bytes: 7-byte MBAP header + 2-byte exception PDU
	uint8_t tx_buf[9];

	// MBAP Transaction ID (high byte): echoed from request so client can match the reply
	tx_buf[0] = rx_buf[0];
	// MBAP Transaction ID (low byte): echoed from request
	tx_buf[1] = rx_buf[1];
	// MBAP Protocol ID (high byte): 0x0000 identifies the Modbus protocol
	tx_buf[2] = 0x00;
	// MBAP Protocol ID (low byte)
	tx_buf[3] = 0x00;
	// MBAP Length (high byte): number of remaining bytes following this field
	tx_buf[4] = 0x00;
	// MBAP Length (low byte): 3 bytes follow (Unit ID + Exception FC + Exception Code)
	tx_buf[5] = 0x03;
	// MBAP Unit ID (slave identifier): echoed from the incoming request
	tx_buf[6] = rx_buf[6];
	// Exception Function Code: set MSB (0x80) of requested FC to flag an error (e.g., 0x10 -> 0x90)
	tx_buf[7] = rx_buf[7] | 0x80;
	// Modbus Exception Code (0x01 = Illegal Function, 0x02 = Illegal Address, 0x03 = Illegal Value)
	tx_buf[8] = exc_code;

	// Queue the 9-byte response in LwIP; TCP_WRITE_FLAG_COPY copies tx_buf safely before this local stack array goes out of scope
	tcp_write(tpcb, tx_buf, 9, TCP_WRITE_FLAG_COPY);
	// Flush the LwIP send queue immediately instead of waiting for Nagle/delayed segments
	tcp_output(tpcb);
}

// Processes updated Modbus holding registers and triggers the corresponding FS/LCD actions
static void modbus_process_registers(uint16_t start_addr, uint16_t reg_count) {
	// Calculate the last register address that was written in this request
	uint16_t end_addr = start_addr + reg_count - 1;

	// Reg 01 - 03: Background color (8-bit R, G, B)
	if (start_addr <= 3 && end_addr >= 1) {
		// Extract the lower 8 bits of each color register
		uint8_t bg_r = (uint8_t)(modbus_regs[1] & 0xFF);
		uint8_t bg_g = (uint8_t)(modbus_regs[2] & 0xFF);
		uint8_t bg_b = (uint8_t)(modbus_regs[3] & 0xFF);
		printf("[Modbus] Action -> Background RGB: (%u, %u, %u)\r\n", bg_r, bg_g, bg_b);

		// Pack RGB values into the LCD Color struct and update the background color
		Color bg_color = { bg_r, bg_g, bg_b };
		lcd_err_t lcd_err = LCD_bg_set_color(bg_color);
		if (lcd_err != 0) {
			printf("[Modbus] Error: LCD_bg_set_color failed (%u)\r\n", lcd_err);
		}
	}

	// Reg 04 - 06: Text color (8-bit R, G, B)
	if (start_addr <= 6 && end_addr >= 4) {
		// Extract the lower 8 bits of each text color register
		uint8_t txt_r = (uint8_t)(modbus_regs[4] & 0xFF);
		uint8_t txt_g = (uint8_t)(modbus_regs[5] & 0xFF);
		uint8_t txt_b = (uint8_t)(modbus_regs[6] & 0xFF);
		printf("[Modbus] Action -> Text RGB: (%u, %u, %u)\r\n", txt_r, txt_g, txt_b);

		// Pack RGB values into the LCD Color struct and update the text color
		Color txt_color = { txt_r, txt_g, txt_b };
		lcd_err_t lcd_err = LCD_txt_set_color(txt_color);
		if (lcd_err != 0) {
			printf("[Modbus] Error: LCD_txt_set_color failed (%u)\r\n", lcd_err);
		}
	}

	// Reg 07: Image number
	if (start_addr <= 7 && end_addr >= 7) {
		uint16_t img_nr = modbus_regs[7];
		printf("[Modbus] Action -> Select image #%u\r\n", img_nr);

		// Retrieve a NULL-terminated list of all files in the filesystem
		file_ID *files = fs_search_files("*");
		if (files != NULL) {
			uint16_t match_count = 0;
			file_ID selected_file = NULL;
			const char *selected_fname = NULL;
			const char *selected_ext = NULL;

			// Iterate through all files and count supported graphic formats
			for (uint16_t i = 0; files[i] != NULL; i++) {
				const char *fname = fs_get_filename(files[i]);
				// Find the file extension starting at the last '.'
				const char *ext = strrchr(fname, '.');
				if (ext == NULL) {
					continue;
				}

				// Check for graphic formats supported by lcd.h
				if (strcmp(ext, ".smiile") == 0 ||
				    strcmp(ext, ".bliss") == 0  ||
				    strcmp(ext, ".raw") == 0) {
					match_count++;
					// 1-based indexing: 1 corresponds to the first matching image
					// (If 0-based indexing is preferred, use (match_count - 1) == img_nr)
					if (match_count == img_nr) {
						selected_file = files[i];
						selected_fname = fname;
						selected_ext = ext;
						break;
					}
				}
			}

			// Display the selected file using the matching LCD API function
			if (selected_file != NULL) {
				printf("[Modbus] Action -> Display file: %s\r\n", selected_fname);
				lcd_err_t lcd_err = 0;

				if (strcmp(selected_ext, ".smiile") == 0) {
					lcd_err = LCD_smiile_display((char *)selected_fname);
				} else if (strcmp(selected_ext, ".bliss") == 0) {
					lcd_err = LCD_bliss_display((char *)selected_fname);
				} else if (strcmp(selected_ext, ".raw") == 0) {
					// Verify that the raw RGB565 file matches the exact LCD dimensions
					uint32_t fsize = fs_get_filesize(selected_file);
					if (fsize == (LCD_WIDTH * LCD_HEIGHT * sizeof(uint16_t))) {
						const uint16_t *raw_data = (const uint16_t *)fs_get_file_addr(selected_file);
						lcd_err = LCD_img_display_raw(raw_data, LCD_WIDTH, LCD_HEIGHT);
					} else {
						printf("[Modbus] Error: raw image size mismatch (%lu bytes)\r\n", (unsigned long)fsize);
					}
				}

				if (lcd_err != 0) {
					printf("[Modbus] Error: LCD display failed (%u)\r\n", lcd_err);
				}
			} else {
				printf("[Modbus] Error: image #%u not found (total=%u)\r\n", img_nr, match_count);
			}

			// Mandatory: free the heap-allocated file list returned by fs_search_files()
			free(files);
		} else {
			printf("[Modbus] Error: fs_search_files returned NULL\r\n");
		}
	}

	// Reg 08: Audio number (Audio API is not implemented in this project)
	if (start_addr <= 8 && end_addr >= 8) {
		uint16_t audio_nr = modbus_regs[8];
		printf("[Modbus] Action -> Select audio #%u (Audio API not implemented)\r\n", audio_nr);
	}

	// Reg 09 - 208: ASCII text ('\0'-terminated)
	if (start_addr <= 208 && end_addr >= 9) {
		// Buffer for up to 200 characters plus the terminating '\0'
		char text_buf[201];
		uint16_t idx = 0;

		// Read one ASCII character (lower 8 bits) per register until '\0' or end of range
		for (uint16_t addr = 9; addr <= 208; addr++) {
			char c = (char)(modbus_regs[addr] & 0xFF);
			// Allow only 7-bit ASCII characters to prevent invalid UTF-8 panics in Rust
			if ((uint8_t)c > 0x7F) {
				c = '?';
			}
			text_buf[idx++] = c;
			if (c == '\0') {
				break;
			}
		}
		// Safety guarantee: ensure the string is always null-terminated
		text_buf[200] = '\0';

		printf("[Modbus] Action -> Display text: \"%s\"\r\n", text_buf);
		// Render the text string onto the LCD
		lcd_err_t lcd_err = LCD_txt_display(text_buf);
		if (lcd_err != 0) {
			printf("[Modbus] Error: LCD_txt_display failed (%u)\r\n", lcd_err);
		}
	}
}


// LwIP callback invoked when TCP payload data arrives or the connection is closed
static err_t modbus_recv(void *arg, struct tcp_pcb *tpcb, struct pbuf *p, err_t err) {
	// If LwIP reports an error while a pbuf is still attached, free it and forward the error
	if (err != ERR_OK && p != NULL) {
		pbuf_free(p);
		return err;
	}

	// In LwIP, p == NULL indicates that the remote client has closed the TCP connection
	if (p == NULL) {
		printf("[Modbus] Info: client closed the connection\r\n");
		// Detach the receive callback before closing the PCB
		tcp_recv(tpcb, NULL);
		tcp_close(tpcb);
		return ERR_OK;
	}

	// If the incoming payload exceeds our 300-byte buffer, log an error,
	// inform LwIP that the bytes were processed (to update the TCP window), and free the pbuf
	if (p->tot_len > 300) {
		printf("[Modbus] Error: received too much data (%u bytes, max 300)\r\n", (unsigned int)p->tot_len);

		tcp_recved(tpcb, p->tot_len);
		pbuf_free(p);

		return ERR_OK;
	}

	// Local buffer to store the received payload
	uint8_t rx_buf[300];
	// Store the total length of the pbuf chain
	uint16_t len = p->tot_len;

	// Copy the payload from the pbuf chain into rx_buf
	pbuf_copy_partial(p, rx_buf, len, 0);

	// Acknowledge receipt of the data to the LwIP TCP stack
	tcp_recved(tpcb, len);
	// Free the pbuf memory
	pbuf_free(p);

	// Print the raw incoming Modbus TCP bytes in hexadecimal for debugging
	printf("[Modbus] Received (%u bytes): ", (unsigned int)len);
	for (int i = 0; i < len; i++) {
		printf("[Modbus] %02X ", rx_buf[i]);
	}
	printf("\r\n");

	// Verify minimum Modbus TCP frame size (7-byte MBAP header + 1-byte Function Code = 8 bytes)
	// and check that the Protocol ID (bytes 2..3) is 0x0000 (Modbus protocol)
	if (len < 8 || rx_buf[2] != 0x00 || rx_buf[3] != 0x00) {
		// Log malformed or non-Modbus packet and ignore frame (pbuf is already freed)
		printf("[Modbus] Error: invalid Modbus TCP frame\r\n");
		return ERR_OK;
	}

	// Verify the MBAP Length field (bytes 4..5) according to the Modbus TCP specification
	uint16_t mbap_len = ((uint16_t)rx_buf[4] << 8) | rx_buf[5];
	if (mbap_len < 2 || (uint32_t)len < ((uint32_t)6 + mbap_len)) {
		printf("[Modbus] Error: invalid MBAP length (%u, received %u)\r\n", mbap_len, len);
		return ERR_OK;
	}

	// Extract the Modbus Function Code (first byte of the PDU, right after the 7-byte MBAP header)
	uint8_t func_code = rx_buf[7];

	// Only Function Code 0x10 (Write Multiple Registers) is implemented for this server
	if (func_code != 0x10) {
		printf("[Modbus] Error: unsupported function code 0x%02X\r\n", func_code);
		// Reply with Modbus Exception 0x01 (Illegal Function) and abort processing
		modbus_send_exception(tpcb, rx_buf, 0x01);
		return ERR_OK;
	}

	// A valid 0x10 request requires at least 13 bytes before the register data starts:
	// 7 (MBAP) + 1 (FC) + 2 (Start Addr) + 2 (Quantity) + 1 (Byte Count)
	if (len < 13) {
		// Reply with Modbus Exception 0x03 (Illegal Data Value) to avoid out-of-bounds reads on rx_buf
		modbus_send_exception(tpcb, rx_buf, 0x03);
		return ERR_OK;
	}

	// Reconstruct 16-bit Big-Endian values from the network buffer into Little-Endian STM32 variables
	// Starting register address (MSB in byte 8, LSB in byte 9)
	uint16_t start_addr = ((uint16_t)rx_buf[8] << 8) | rx_buf[9];
	// Quantity of registers to write (MSB in byte 10, LSB in byte 11)
	uint16_t reg_count  = ((uint16_t)rx_buf[10] << 8) | rx_buf[11];
	// Number of data bytes following in the payload
	uint8_t  byte_count = rx_buf[12];

	// Validate Modbus 0x10 rules: quantity must be 1..123 (Modbus spec limit), byte_count must equal 2 * quantity,
	// and the actual received TCP payload length must contain all promised data bytes (13 header bytes + byte_count)
	if (reg_count < 1 || reg_count > 123 || byte_count != (reg_count * 2) || len < (13 + byte_count)) {
		printf("[Modbus] Error: invalid data value\r\n");
		// Reply with Modbus Exception 0x03 (Illegal Data Value) before accessing register data
		modbus_send_exception(tpcb, rx_buf, 0x03);
		return ERR_OK;
	}

	// For Function Code 0x10, mbap_len must always equal 7 + byte_count (Unit ID + FC + Start Addr + Quantity + Byte Count + data)
	if (mbap_len != (uint16_t)(7 + byte_count)) {
		printf("[Modbus] Error: MBAP length mismatch with byte_count\r\n");
		modbus_send_exception(tpcb, rx_buf, 0x03);
		return ERR_OK;
	}

	// Verify that the requested address range falls strictly within the defined register map (1 to 208)
	// Cast start_addr to uint32_t to prevent 16-bit integer overflow when computing the ending register address
	if (start_addr < 1 || ((uint32_t)start_addr + reg_count - 1) > 208) {
		printf("[Modbus] Error: invalid address (start=%u, count=%u)\r\n", start_addr, reg_count);
		// Reply with Modbus Exception 0x02 (Illegal Data Address) before writing out of bounds
		modbus_send_exception(tpcb, rx_buf, 0x02);
		return ERR_OK;
	}

	// Loop through all received registers; payload data starts at byte 13 (2 Big-Endian bytes per register)
	for (uint16_t i = 0; i < reg_count; i++) {
		// Combine high byte (13 + i*2) and low byte (14 + i*2) into a 16-bit value and store at the target register index
		modbus_regs[start_addr + i] = ((uint16_t)rx_buf[13 + i * 2] << 8) | rx_buf[14 + i * 2];
		// Print stored register value for debugging
		printf("[Modbus] Reg[%u] = %u\r\n", start_addr + i, modbus_regs[start_addr + i]);
	}

	// Execute the LCD/FS actions corresponding to the updated registers
	modbus_process_registers(start_addr, reg_count);

	// Build the standard 12-byte Modbus TCP acknowledgement for Function Code 0x10:
	// 7-byte MBAP header + 1-byte FC + 2-byte Start Address + 2-byte Quantity of Registers
	uint8_t tx_buf[12];
	// MBAP Transaction ID (high byte): echoed from request
	tx_buf[0]  = rx_buf[0];
	// MBAP Transaction ID (low byte): echoed from request
	tx_buf[1]  = rx_buf[1];
	// MBAP Protocol ID (high byte): 0x0000 specifies Modbus protocol
	tx_buf[2]  = 0x00;
	// MBAP Protocol ID (low byte)
	tx_buf[3]  = 0x00;
	// MBAP Length (high byte): number of remaining bytes following this field
	tx_buf[4]  = 0x00;
	// MBAP Length (low byte): 6 bytes follow (Unit ID + FC + Start Addr + Quantity)
	tx_buf[5]  = 0x06;
	// MBAP Unit ID: echoed from request
	tx_buf[6]  = rx_buf[6];
	// Function Code 0x10 (MSB clear = normal response, no exception)
	tx_buf[7]  = 0x10;
	// Start Address (high byte): echoed from request (already Big-Endian)
	tx_buf[8]  = rx_buf[8];
	// Start Address (low byte): echoed from request
	tx_buf[9]  = rx_buf[9];
	// Quantity of Registers (high byte): echoed from request (already Big-Endian)
	tx_buf[10] = rx_buf[10];
	// Quantity of Registers (low byte): echoed from request
	tx_buf[11] = rx_buf[11];

	// Queue the 12-byte response in LwIP; TCP_WRITE_FLAG_COPY copies tx_buf before this local stack array goes out of scope
	tcp_write(tpcb, tx_buf, 12, TCP_WRITE_FLAG_COPY);
	// Force immediate transmission so the client does not wait or time out
	tcp_output(tpcb);

	return ERR_OK;
}


// Static callback function: only visible within this .c file (unlike modbus_server_init).
// Placed above modbus_server_init so it can be registered without a separate forward declaration.
static err_t modbus_accept(void *arg, struct tcp_pcb *tpcb, err_t err) {
	// Verify that the new client connection was established without errors
	if (err != ERR_OK || tpcb == NULL) {
		printf("[Modbus] Error: failed to accept incoming connection (err=%d)\r\n", (int)err);
		return ERR_VAL;
	} else {
		printf("[Modbus] Info: new client connected\r\n");

		// Register the receive callback for this client connection
		tcp_recv(tpcb, modbus_recv);
		return ERR_OK;
	}
}


// Initializes the default Modbus register colors and starts the TCP server on port 502
void modbus_server_init(void) {
	// Set default colors (white background, black text)
	modbus_regs[1] = 255;
	modbus_regs[2] = 255;
	modbus_regs[3] = 255;
	modbus_regs[4] = 0;
	modbus_regs[5] = 0;
	modbus_regs[6] = 0;

	// tcp_pcb holds all state information for a network connection; connection points to this struct
	struct tcp_pcb *connection;

	// Variable to store LwIP error codes
	err_t err;

	// Allocate a new tcp_pcb from the LwIP memory pool
	connection = tcp_new();

	if (connection != NULL) {
		// Bind the connection to any local IP address on port 502 (Modbus TCP)
		err = tcp_bind(connection, IP_ADDR_ANY, 502);

		if (err != ERR_OK) {
			printf("[Modbus] Error: port 502 is not free (err=%d)\r\n", (int)err);
			tcp_close(connection);
			return;
		}

		// Put the PCB into listening mode to wait for incoming client connections
		connection = tcp_listen(connection);

		if (connection != NULL) {
			// Register the accept callback to handle incoming client connections
			tcp_accept(connection, modbus_accept);
			printf("Info: Modbus TCP server started on port 502\r\n");
		} else {
			// Print an error message if tcp_listen could not allocate a listening PCB
			printf("[Modbus] Error: memory is full (tcp_listen failed)\r\n");
		}
	} else {
		// Print an error message if tcp_new could not allocate a PCB
		printf("[Modbus] Error: memory is full (tcp_new failed)\r\n");
	}
}
