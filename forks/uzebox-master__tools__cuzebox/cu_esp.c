/*
 *  esp peripheral (on UART)
 *
 *  Copyright (C) 2016
 *    Sandor Zsuga (Jubatian)
 *  Uzem (the base of CUzeBox) is copyright (C)
 *    David Etherton,
 *    Eric Anderton,
 *    Alec Bourque (Uze),
 *    Filipe Rinaldi,
 *    Sandor Zsuga (Jubatian),
 *    Matt Pandina (Artcfox)
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/



#include "cu_esp.h"
#include "cu_types.h"


/* esp state */
static cu_state_esp_t esp_state;



/* esp state machine */
/* Parameter position mask & shift */
#define STAT_PPMASK  0xC0U
#define STAT_PPSH    6U
/* Read (Data bytes) */
#define STAT_READB   0x00U
/* Wait for instruction */
#define STAT_IDLE    0x01U
/* Read */
#define STAT_READ    0x02U
/* Write */
#define STAT_WRITE   0x03U
/* Write (data bytes) */
#define STAT_WRITEB  0x04U
/* Read mode register */
#define STAT_RMODE   0x05U
/* Write mode register */
#define STAT_WMODE   0x06U
/* Sink (don't accept further data) */
#define STAT_SINK    0x07U



/*
** Resets esp peripheral. Cycle is the CPU cycle when it happens which
** might be used for emulating timing constraints.
*/
void  cu_esp_reset(auint cycle)
{
// esp_state.mode = 0x40U; /* Normal AT mode */
// esp_state.data = 0xFFU;
// esp_state.state = STAT_BOOT;
}



/*
** Sets chip select's state, TRUE to enable, FALSE to disable.
*/
void  cu_esp_cs_set(sint8 ena, auint cycle)
{


}



/*
** Sends a byte of data to the esp. The passed cycle corresponds the cycle
** when it was clocked out of the AVR.
*/
void  cu_esp_send(auint data, auint cycle){
// auint ppos;
printf("ESP got a byte\n");
	return;
}



/*
** Receives a byte of data from the esp. The passed cycle corresponds the
** cycle when it must start to clock into the AVR. 0xFF is sent when the card
** tri-states the line.
*/
auint cu_esp_recv(auint cycle){
printf("ESP requested for a byte\n");
	return 0;
}



/*
** Returns esp state. It may be written, then the cu_esp_update()
** function has to be called to rebuild any internal state depending on it.
*/
cu_state_esp_t* cu_esp_get_state(void){
	return &esp_state;
}



/*
** Rebuild internal state according to the current state. Call after writing
** the esp state.
*/
void  cu_esp_update(void){
}




void cu_esp_uzebox_write(uint8 val, auint cycle){ /* host side has written a UART byte */
	printf("ESP uzebox write %d\n", val);
	
	/* need to set a delay until a write can happen again */
	esp_state.write_ready_cycle = (cycle + esp_state.baud_delay_cycles); /* baud_delay_cycles is recalculated everytime UART flags are changed */
	esp_state.write_buf[esp_state.write_buf_pos_in++] = val;

	if(esp_state.user_input_mode == ESP_USER_MODE_UNVARNISHED){ /* sending time window mode? */
		if(cycle >= esp_state.unvarnished_end_cycle){
			esp_state.unvarnished_end_cycle = WRAP32(cycle + ESP_UNVARNISHED_DELAY); /* set next end event */
			//cu_esp_unvarnished_send(esp_state.write_buf);
		}

	}else if(esp_state.user_input_mode == ESP_USER_MODE_SEND){ /* send fixed length mode(prefixed with send command)? */
		esp_state.remaining_send_bytes--;
		if(esp_state.remaining_send_bytes == 0){ /* last byte received for a send? */
			if(1)//cu_esp_send(esp_state.write_buf) == 0)
				cu_esp_txp((const char*)"SEND OK\r\n");
			else
				cu_esp_txp((const char*)"ERROR\r\n");

			esp_state.user_input_mode = ESP_USER_MODE_AT;	
		}

	}else if(esp_state.user_input_mode == ESP_USER_MODE_AT){
		if(val == '\n' && esp_state.write_buf_pos_in > 1 && esp_state.write_buf[esp_state.write_buf_pos_in-2] == '\r'){ /* AT mode, and something that ends with "\r\n"? */
			esp_state.write_buf[esp_state.write_buf_pos_in] = '\0'; /* terminate it as a string */
			cu_esp_process_at(esp_state.write_buf);
			esp_state.write_buf_pos_in = 0UL;
			esp_state.write_buf[0] = '\0';
		}
	}else{ /* ESP_USER_MODE_PASSTHROUGH serial/TTY passthrough mode, interface with physical UART on the host machine */

	}
}


auint cu_esp_uzebox_write_ready(auint cycle){

	if(cycle >= esp_state.write_ready_cycle){
		esp_state.write_ready_cycle = 0UL;
		return (1<<UDRE0);
	}

	return 0;
}




auint cu_esp_uzebox_read(auint cycle){ /* host side has attempted to receive a UART byte */

	if(esp_state.read_buf_pos_out == esp_state.read_buf_pos_in){ /* no new data? return the last byte sent */
		printf("read, but no data is buffered\n");
		return esp_state.last_read_byte;
	}

	auint val = esp_state.read_buf[esp_state.read_buf_pos_out++];
	if(esp_state.read_buf_pos_out >= sizeof(esp_state.read_buf))
		esp_state.read_buf_pos_out = 0UL;

	if(esp_state.read_buf_pos_in == esp_state.read_buf_pos_out){ /* that was the last byte ready? */
		esp_state.read_buf_pos_in = esp_state.read_buf_pos_out = 0UL;
		esp_state.last_read_byte = val; /* keep track of this, so we can send it if a byte is read but we have nothing buffered */
	}
	printf("ESP uzebox read %d, cycle %d\n", val, cycle);
	esp_state.rx_baud_delay_cycles = (cycle + esp_state.baud_delay_cycles); /* baud_delay_cycles is recalculated everytime UART flags are changed */
	return val;
}

auint cu_esp_uzebox_read_ready(auint cycle){
//return (1<<RXC0);
	if(cycle >= esp_state.read_ready_cycle){
		esp_state.read_ready_cycle = 0UL;
		if(esp_state.read_buf_pos_in != esp_state.read_buf_pos_out){
			printf("read ready\n");
			return (1<<RXC0);
		}
	}
//printf("read NOT READY\n");
	return 0;
}


void cu_esp_uzebox_modify(auint port, auint val, auint cycle){ /* host side has modified UART settings */

//  case CU_IO_UCSR0B: /* Rx/Tx on/off */
//  case CU_IO_UCSR0A: /* UART double speed mode */
//  case CU_IO_UCSR0C: /* UART frame settings(ie 8N1) */

printf("ESP uzebox modify port: %d, val: %d, cycle: %d\n", port, val, cycle);
	switch(port){
		case CU_IO_UCSR0A: /* UART double speed mode */
		printf("Double speed mode\n");
		break;

		case CU_IO_UCSR0B: /* Rx/Tx on/off */
		printf("Rx/Tx on/off\n");
		break;

		case CU_IO_UCSR0C: /* frame settings(ie 8N1) */
		printf("frame settings\n");
		break;
	}
	esp_state.baud_delay_cycles = 8000;
//while(1);
}




auint cu_esp_net_last_error(){
	return 0;//return errno;
}

auint cu_esp_atoi(char *str){
	return atoi(str);
}



void cu_esp_reset_pin(uint8 state, auint cycle){
	printf("ESP reset pin set: %d\n", state);
esp_state.read_buf_pos_in = esp_state.read_buf_pos_out = 0UL;
cu_esp_txp(start_up_string);
}

void cu_esp_first_tick(){

	cu_esp_load_config(); /* Load up preferences */
	esp_state.baud_delay_cycles = 2967;
	cu_esp_at_ciobaud((sint8 *)"AT+CIOBAUD=9600\r\n"); /* Forces BaudDivisor to default 9600 */
	esp_state.read_buf_pos_in = 0; /* consume output of the above */
	esp_state.wifi_timer = 1;
	esp_state.wifi_delay = 0; /* On emulator start wifi is connected, as if Uzebox just switched from a game setup rom and did not reset module */
	esp_state.state |= (ESP_READY|ESP_DID_FIRST_TICK|ESP_AP_CONNECTED); /* Uzebox thread waits until we set first tick */
	cu_esp_init_sockets();
}


void cu_esp_tickOLD(){

	while (1){

		if (!(esp_state.state & ESP_DID_FIRST_TICK))	/* First tick since thread started */
			cu_esp_first_tick();
	
		while (cu_esp_handle_reset());

		cu_esp_timed_stall(0); /* synchronizes UART buffers, do not run again until Uzebox does */
		if (!esp_state.reset_pin)
			continue;

		if (esp_state.rx_await_time){ /* Unvarnished mode is active */


			if (esp_state.rx_await_time > (ESP_UNVARNISHED_DELAY)){

				if (esp_state.rx_buf_bytes == 3 && !strncmp((char *)&esp_state.cmd_buf,"+++",3)){ /* End unvarnished mode */
					esp_state.rx_await_time = 0; /* Disable unvarnished mode when we receive a packet consisting of only "+++" */
					esp_state.rx_buf_bytes = 0;
					return;
				}else
					esp_state.rx_await_time -= ESP_UNVARNISHED_DELAY;

				if (esp_state.rx_buf_bytes){
				//	cu_esp_net_send(esp_state.send_to_socket,(const char *)esp_state.rx_buf,esp_state.rx_buf_bytes,0);
					esp_state.rx_await_bytes = 0;
					esp_state.rx_buf_bytes = 0;
				}
			}

		}else if (esp_state.rx_buf_new_data && !esp_state.avr_rx_buf_bytes){ /* Uzebox is still behind on UART time, wait */
			cu_esp_process_at(esp_state.write_buf); /* Big heavy function */
			esp_state.rx_buf_new_data = 0;
			continue;
		}
		cu_esp_process_ipd();

		if (esp_state.flash_dirty)
			cu_esp_save_config();
	}

}


void cu_esp_clear_at_command(){

	/* Remove 1 AT command from the RX buffer, put any following bytes at the buffer start */
	uint32 i=0,j=0;

	while (esp_state.rx_buf[i++] != '\r' && esp_state.rx_buf[i] != '\n'){i++;}
	for (j=0;i<esp_state.rx_buf_bytes;i++)esp_state.rx_buf[j++] = esp_state.rx_buf[i];

	esp_state.rx_buf_bytes = j;
	esp_state.rx_buf_pos = 0;
	esp_state.rx_buf[esp_state.rx_buf_bytes] = '\0'; /* Terminate string for strncmp(), etc. */
}



void cu_esp_txp(const char *s){ /* Write const string to tx buffer(eventually makes it to Uzebox rx) */
	auint slen = strlen(s);
	if((esp_state.read_buf_pos_in < esp_state.read_buf_pos_out) && ((esp_state.read_buf_pos_in + slen) >= esp_state.read_buf_pos_out)){ /* this string will fill the buffer? */
		esp_state.read_buf_pos_in = esp_state.read_buf_pos_out = 0UL; /* real device is unpredictable is you spam it, we just trash the buffer and send error instead of trying to model that inner state... */
		cu_esp_txp_error();
		return;
	}
	if((esp_state.read_buf_pos_in + slen) >= sizeof(esp_state.read_buf)){ /* have to split across the end/beginning of the circular buffer? */
		strncpy((char *)esp_state.read_buf+esp_state.read_buf_pos_in, s, (sizeof(esp_state.read_buf)-(esp_state.read_buf_pos_in+1)));
		slen -= (sizeof(esp_state.read_buf)-(esp_state.read_buf_pos_in+1));
		esp_state.read_buf_pos_in = 0;
		cu_esp_txp(s+slen);//recursion to handle the remaining string(to recheck if we will overfill the buffer)
		return;
	}
	strcpy((char *)esp_state.read_buf+esp_state.read_buf_pos_in, s);
	esp_state.read_buf_pos_in += slen;
}


void cu_esp_txi(sint32 i){
	char buf[8];
	sprintf(buf,"%i",i);
	cu_esp_txp(buf);
}


sint32 cu_esp_init_sockets(){

	/* if (esp_state.debug_level)	cu_esp_debug("esp_cu_esp_init_sockets() Start",0); */
#if WINDOWS
	WSADATA WSAData;
	if (WSAStartup(MAKEWORD(2,2),&WSAData)){
		printf("Failed for Winsock 2.2 reverting to 1.1\n");
		if (WSAStartup(MAKEWORD(1,1),&WSAData)){
			cu_esp_debug("Failed on WSAStartup()",WSAGetLastError());
			return ESP_SOCKET_ERROR;
		}
	}
#elif LINUX

#endif
	for (sint32 i=0;i<5;i++)
		esp_state.socks[i] = ESP_INVALID_SOCKET;

/*
   const int val=255;
    int i, sd;
    struct packet pckt;
    struct sockaddr_in r_addr;
    int loop;
    struct hostent *hname;
    struct sockaddr_in addr_ping,*addr;
	pid = getpid();
	hname = gethostbyname(adress);
	bzero(&addr_ping, sizeof(addr_ping));
    addr_ping.sin_family = hname->h_addrtype;
    addr_ping.sin_port = 0;
    addr_ping.sin_addr.s_addr = *(long*)hname->h_addr;
    addr = &addr_ping;
	PingSock = socket(PF_INET,SOCK_RAW,IPPROTO_ICMP);
	if (PingSock == ESP_INVALID_SOCKET){
		printf("Failed to create RAW socket, ping cannot succeed\n");
		return 0;
	}
	
    if (setsockopt(PingSock,SOL_IP,IP_TTL,&val, sizeof(val)) != 0)
    {
        perror("Set TTL option");
        return 1;
    }
    if ( fcntl(sd, F_SETFL, O_NONBLOCK) != 0 )
    {
        perror("Request nonblocking I/O");
        return 1;
    }
*/
	return 0;
}


uint16 cu_esp_checksum(void *b, sint32 len){ /* Standard 1s complement checksum */

	sint16 *buf = b;
	uint32 sum=0;
	uint16 result;
	for (sum=0;len>1;len-=2)
		sum += *buf++;
	if (len==1)
		sum += *(unsigned char*)buf;
	sum = (sum >> 16) + (sum & 0xFFFF);
	sum += (sum >> 16);
	result = ~sum;
	return result;
}


//TODO
void cu_esp_at_savetranslink(sint8 *cmd_buf){}
void cu_esp_at_sysmsg(sint8 *cmd_buf){}
void cu_esp_at_sleep(sint8 *cmd_buf){}
void cu_esp_at_cipsntptime(sint8 *cmd_buf){}
void cu_esp_at_sysadc(sint8 *cmd_buf){}
void cu_esp_at_sysram(sint8 *cmd_buf){}
void cu_esp_at_cwlapopt(sint8 *cmd_buf){}
void cu_esp_at_sysgpioread(sint8 *cmd_buf){}
void cu_esp_at_cwhostname(sint8 *cmd_buf){}
void cu_esp_at_cwstopdiscover(sint8 *cmd_buf){}
void cu_esp_at_cwstartdiscover(sint8 *cmd_buf){}
void cu_esp_at_wps(sint8 *cmd_buf){}
void cu_esp_at_rfvdd(sint8 *cmd_buf){}
void cu_esp_at_wakeupgpio(sint8 *cmd_buf){}
void cu_esp_at_sysgpiowrite(sint8 *cmd_buf){}
void cu_esp_at_sysgpiodir(sint8 *cmd_buf){}
void cu_esp_at_sysiogetcfg(sint8 *cmd_buf){}
void cu_esp_at_sysiosetcfg(sint8 *cmd_buf){}
void cu_esp_at_cipbufrecvmode(sint8 *cmd_buf){}
void cu_esp_at_cipbufcheckseq(sint8 *cmd_buf){}
void cu_esp_at_cipbufrecvlen(sint8 *cmd_buf){}
void cu_esp_at_cipbufrecvdata(sint8 *cmd_buf){}
void cu_esp_at_mdns(sint8 *cmd_buf){}
void cu_esp_at_cipsntpcfg(sint8 *cmd_buf){}
void cu_esp_at_cipsslconf(sint8 *cmd_buf){}
void cu_esp_at_cipsslsize(sint8 *cmd_buf){}
void cu_esp_at_cipdomain(sint8 *cmd_buf){}
void cu_esp_at_cipservermaxconn(sint8 *cmd_buf){}

void cu_esp_at_cwsap(sint8 *cmd_buf){ /* Get or set wifi credentials for softAP */

	if (!strncmp((char*)&cmd_buf[3+5],"?\r\n",3) || !strncmp((char*)&cmd_buf[3+5],"_CUR?\r\n",7) || !strncmp((char*)&cmd_buf[3+5],"_DEF?\r\n",7)){ /* Query only */
		/* if (esp_state.debug_level)	cu_esp_debug("CWSAP QUERY ONLY",0); */
		char sapbuffer[256];
		if (!strncmp((char*)&cmd_buf[3+5],"_DEF?\r\n",7)){ /* Must read default saved version in case current version is different */
		/* TODO TODO */
		
		}else
			sprintf(sapbuffer,"\"%s\",\"%s\",%d,%d\r\n",esp_state.soft_ap_name,esp_state.soft_ap_pass,esp_state.soft_ap_channel,esp_state.soft_ap_encryption);
printf("\nCWSAP:%s\n",sapbuffer);
		cu_esp_txp(sapbuffer);
		cu_esp_txp_ok();
		return;
	}

	sint32 at_error = 0;
	sint32 i;

	/* TODO SUPPORT _CUR AND _DEF */
	if (cmd_buf[3+6] != '"'){ /* Must start with '"' */
			at_error = 1;
		}else{
			for (i=(3+7);i<(3+7)+64;i++){
				if (cmd_buf[i] == '"'){ /* Got terminating '"' */
					continue;
				}
				if (i == (3+7)+64-1){ /* Too long or wasn't properly terminated */
					at_error = 2;
					break;
				}
			}
		
		}
		if (at_error){
			cu_esp_txp_error();
			return;
		}
//		sprintf(esp_state.soft_ap_name,"%s",(char *)&cmd_buf[3+8]);
//		sprintf(esp_state.soft_ap_pass,"%s",(char *)&cmd_buf[3+8]);
		/* Don't care, we will just let it work for now */
		cu_esp_txp_ok();
}


void cu_esp_at_cipmode(sint8 *cmd_buf){ /* Set the packet send mode */

	/* Command does not support query in any firmware? */
	if (cmd_buf[11] < '0' || cmd_buf[11] > '1')
		cu_esp_txp_error();
	else
		esp_state.cip_mode = cmd_buf[11] - '0';
	
	cu_esp_txp_ok();
}


void cu_esp_at_cwlap(sint8 *cmd_buf){ /* List all available WiFi access points */

	/* if (esp_state.debug_level > 0)	cu_esp_debug("CWLAP list access points",0); */
	
	esp_state.state |= ESP_LIST_APS; /* TODO WHY ??? */
	char ap_buffer[128];
//	uint32 ap_pos = 0;
	sint32 i;

	cu_esp_timed_stall(ESP_AT_CWLAP_DELAY);
	for (i=0;i<ESP_NUM_FAKE_APS;i++){
		sprintf(ap_buffer,"+CWLAP:(1,\"%s\",-%i,\"%02x:%02x:%02x:%02x:%02x:%02x\")\r\n",fake_ap_name[i],rand()%100,rand()%256,rand()%256,rand()%256,rand()%256,rand()%256,rand()%256);
		cu_esp_txp(ap_buffer);
		cu_esp_timed_stall(ESP_AT_CWLAP_INTER_DELAY);
	}
asm volatile("": : :"memory"); /* Memory fence */
	cu_esp_txp_ok();
}


void cu_esp_at_cipsend(sint8 *cmd_buf){ /* Send a packet */

	if (!strncmp((char*)&cmd_buf[3+7],"?\r\n",3)){ /* Query only */
		/* if (esp_state.debug_level > 0)	cu_esp_debug("CIPSEND QUERY ONLY",0); */
			
		if ( (esp_state.state & ESP_AP_CONNECTED) && (esp_state.socks[0] != ESP_INVALID_SOCKET))
			cu_esp_txp_ok(); /* Sends should succeed */
		else{ /* No way we could send a packet */
printf("QUERY BAD SOCKET\n");
			cu_esp_txp_error();
		}

		return;

	}else if (cmd_buf[3+7] == '\r' && cmd_buf[3+8] == '\n'){ /* Enter unvarnished transmission mode */
printf("UNVARNISHED\n");
		if (0)//esp_state.cip_mode == 1)
			cu_esp_txp_error();
		else{
			esp_state.user_input_mode = ESP_USER_MODE_UNVARNISHED;
			esp_state.unvarnished_end_cycle = 0;
			esp_state.read_buf_pos_in = esp_state.read_buf_pos_out = 0UL;
			cu_esp_txp((const char *)">");
		}
		return;

	}else{ /* Send */

		sint32 connection_num = 0; /* When not MUX, the only active socket is 0 */

		if (esp_state.state & ESP_MUX){ /* Multiple connections mode, must specify connection number */

			connection_num = cmd_buf[3+8]-'0';
			if (connection_num < 0 || connection_num > 3){
				cu_esp_txp_error();
	printf("BAD CONNECTION NUM\n");
				return;
			}

		}else
			printf("send not MUX\n");

		esp_state.send_to_socket = connection_num; /* Store this so we know what socket to set the payload to later */

		if (!(esp_state.state & ESP_AP_CONNECTED) || (esp_state.socks[connection_num] == ESP_INVALID_SOCKET)){ /* Can't send, not connected.(What if we are acting as AP?) */
				
			if (!(esp_state.state & ESP_AP_CONNECTED)){
				/*if (esp_state.debug_level > 0)	cu_esp_debug("Can't SEND, not connected to the AP",0); */
			}else{
				/*if (esp_state.debug_level > 0)	cu_esp_debug("Can't SEND, no connection on socket:",connection_num); */
			}
			cu_esp_txp_error();
			
			return;

		}

		/* if (esp_state.debug_level > 0)	cu_esp_debug("CIPSEND=",0); */
		sint8 i = cmd_buf[3+8];
		if ( (esp_state.state & ESP_AP_CONNECTED)){ /* Must be connected to AP? or what if AP?? */
				
			if (i >= '0' && i < '4' && cmd_buf[3+9] == ','){
					
				sint32 s = cmd_buf[3+8] - '0'; /* Get the socket we will use */
				if (!(esp_state.state & ESP_MUX) && s > 0){
					/* if (esp_state.debug_level > 0)	cu_esp_debug("CIPSEND= cant use connection > 0 without MUX=1",0); */
					
				}else{
					/* if (esp_state.debug_level > 0)	cu_esp_debug("CIPSEND good connection num",s); */
				}

				if (esp_state.socks[s&3] == ESP_INVALID_SOCKET){ /* Error, not connected on this socket */
					/* if (esp_state.debug_level > 0)	cu_esp_debug("Cant send, not connected on socket",s); */

				}else{ /* Socket is good, continue checking format */

					sint32 bad_format = 0;
					for (i=3+10;i<3+10+4;i++){ /* Maximum 4 digit number of bytes to send, in base 10 */
						if (cmd_buf[i] >= '0' && cmd_buf[i] <= '9'){

						}else if (i == 3+10 || cmd_buf[i] != '\r'){ /* Must be >= 1 byte, if not a base 10 number, then must be start of "\r\n" */
							bad_format = 1;
						}else{ /* It's '\r', replace it with a '\0' so Atoi() will work, we will have to replace it with \r later so clean up works */
							cmd_buf[i] = '\0'; /* Must replace with \r later, we keep the value of i after the for loop for this */
							break;
						}
					}
					if (bad_format){ /* Either terminated with no length specified, or got garbage characters before "\r\n" termination */
						/* if (esp_state.debug_level > 0)	cu_esp_debug("CIPSEND=Bad format",0); */

					}else{ /* Format passed, get ready to receive the specified number of bytes(must be > 0) */

						esp_state.rx_await_bytes = cu_esp_atoi((char *)&cmd_buf[3+10]); /* We terminated it with '\0' above */
						/* if (esp_state.debug_level > 0)	cu_esp_debug("CIPSEND format good, waiting for bytes:",esp_state.rx_await_bytes); */
			cmd_buf[i] = '\r'; /* Now we replace the '\0' with '\r' so this command can be removed properly */

			/* TODO DO WE HAVE TO EAT THE BYTES OR JUST UPDATE THE BUFFER POS TO READ FROM?!?!?! */

						if (esp_state.rx_await_bytes){

                                	esp_state.send_to_socket = s; /* Keep track of which socket we will be sending on after waiting for input */
							esp_state.state |= ESP_AWAITING_SEND; /* Next time around, we will receive the bytes */
							cu_esp_txp((const char*)">");
						}else{ /* Atoi says the string == 0 */

						}
					} /* Format passed */
				} /* Socket is good */
			}else{ /* Bad format */
				/* if (esp_state.debug_level > 0)	cu_esp_debug("CIPSEND bad connection num",0); */

			}
		}else{ /* Not connected to AP */
			if (esp_state.socks[0] == ESP_INVALID_SOCKET){

			}
		}
	} /* Send mode(not query only mode) */
}


void cu_esp_at_cwjap(sint8 *cmd_buf){ /* Join a wifi access point, fake, this could use the host hardware to be real */
		
	uint8 at_error = 0;
	sint32 i;
	if (strncmp("?\r\n",(const char *)&cmd_buf[8],3)){ /* Query only */
		/* if (esp_state.debug_level > 0)	cu_esp_debug("CWJAP QUERY",0); */
		if (esp_state.state & ESP_AP_CONNECTED){
			char ap_buffer[64+64];
			sprintf(ap_buffer,"+CWJAP:%s\r\nOK\r\n",esp_state.wifi_name);
			cu_esp_txp(ap_buffer);
		}else{
			cu_esp_txp((const char *)"ERROR\r\n");
printf("jap failed?!?");
		}

	}else{ /* Check the credentials against the fake APs */
		/* TODO HACK */
		cu_esp_timed_stall(ESP_AT_CWJAP_DELAY);
		cu_esp_txp_ok();
		return;
		if (cmd_buf[3+6] != '"'){ /* Must start with '"' */
			at_error = 1;
		}else{
			for (i=(3+7);i;i++){
				if (cmd_buf[i] == '"'){ /* Got terminating '"' */
					break;
				}
				if (i == (3+6)+32){ /* SSID too long or wasn't properly terminated */
					at_error = 2;
					break;
				}
			}
			if (!at_error && cmd_buf[++i] != ',')
				at_error = 3;
			else if (!at_error && cmd_buf[++i] != '"')
				at_error = 4;
			else{ /* Check for valid password */
				for (;i;i++){
					if (cmd_buf[i] == '"'){ /* Got terminating '"' */
						break;
					}
					if (i == (3+6)+32){ /* Password too long or wasn't properly terminated */
						at_error = 5;
						break;
					}
				}
			}

		
		}
		if (at_error){
			cu_esp_txp_error();
			return;
		}
		sprintf((char *)esp_state.wifi_name,"%s",(char *)&cmd_buf[3+8]);
		sprintf((char *)esp_state.wifi_pass,"%s",(char *)&cmd_buf[3+8]);
		esp_state.flash_dirty = 1; /* Make sure this gets saved */
		esp_state.wifi_timer = 1;
		esp_state.wifi_delay = ESP_AT_CWJAP_DELAY+((rand()%1000)*ESP_AT_MS_DELAY);

		cu_esp_txp_ok();
		}

}


void cu_esp_at_cwmode(sint8 *cmd_buf){

	if (!strncmp((char*)&cmd_buf[9],"?\r\n",3)){ /* Query which mode we are in */
		
		if (esp_state.uart_at_mode == 1) /* STA */
			cu_esp_txp((const char*)"CWMODE:1\r\nOK\r\n");
		else if (esp_state.uart_at_mode == 2) /* AP */
			cu_esp_txp((const char*)"CWMODE:2\r\nOK\r\n");
		else /* STA+AP */
			cu_esp_txp((const char*)"CWMODE:3\r\nOK\r\n");

	}else if (cmd_buf[9] == '=' && !strncmp((char*)&cmd_buf[11],"\r\n",2)){ /* Set the mode we are in */

		sint32 mt = cmd_buf[3+7];

		if (mt < '1' || mt > '3'){ /* Bad format */

			/* if (esp_state.debug_level > 0)	cu_esp_debug("bad CWMODE format must be 1,2, or 3",0); */
			cu_esp_txp_error();
			
			return;

		}else{
			/* TODO SAVE THIS TO FLASH?!? */
			cu_esp_txp_ok();
			mt -= '1';
			esp_state.uart_at_mode = mt;

		}

	}else if (!strncmp((char*)&cmd_buf[9],"=?\r\n",4)){ /* Ask what modes are possible(dubious but some firmwares support this??) */
		cu_esp_txp((const char*)"+CWMODE:(1-3)\r\nOK\r\n"); 

	}else if (!strncmp((char*)&cmd_buf[9],"_CUR=",5 && cmd_buf[15] == '\r' && cmd_buf[16] == '\n')){ /* Set the mode but do not save as default to flash */

		sint32 mt = cmd_buf[3+11];

		if (mt < '1' || mt > '3'){ /* Bad format */

			cu_esp_txp_error();
			return;

		}else{

			cu_esp_txp_ok();
			mt -= '1';
			esp_state.uart_at_mode = mt;
		}

	}else{ /* Bad format */
		cu_esp_txp_error();
	}
}


void cu_esp_at(){
	cu_esp_txp_ok();
}


void cu_esp_at_ate(sint8 *cmd_buf){

	if (!strncmp("0\r\n",(const char*)&cmd_buf[3],3)){ /* Turn echo off */
		/* cu_esp_timed_stall(ESP_AT_MS_DELAY*2000); */
		cu_esp_txp_ok();
cu_esp_txp("WIFI GOT IP\r\n"); //HACK HACK
		esp_state.state &= ~ESP_ECHO;

	}else if (!strncmp("1\r\n",(const char*)&cmd_buf[3],3)){ /* Turn echo on */
		cu_esp_txp_ok();
		esp_state.state |= ESP_ECHO;

	}else if (!strncmp("?\r\n",(const char*)&cmd_buf[3],3)){ /* Query only(is this supported?) */
		cu_esp_txp_ok();
	}else{ /* Bad format */
		cu_esp_txp_error();
	}

	return;
}


void cu_esp_at_cipstart(sint8 *cmd_buf){
esp_state.state |= ESP_AP_CONNECTED;//HACK
//	esp_state.state |= ESP_MUX; /* TODO hack */

//	sint32 at_error = 0;
	if (!strncmp((char*)&cmd_buf[3+9],"?\r\n",3)){ /* Query only(supported on any firmware??) */
		/* TODO check that we could send */
		if (esp_state.socks[0] != ESP_INVALID_SOCKET)
			cu_esp_txp_ok();
		
		if (esp_state.state & ESP_AP_CONNECTED) /* Possible to start a connection? */
			cu_esp_txp_ok();
		else
			cu_esp_txp_error();
		return;

	}

	/* Start connection, check AT format */
	sint8 s = cmd_buf[12]; /* AT+CIPSTART=x */
//	uint32 proto;
	uint32 off = 0;

	if (esp_state.state & ESP_MUX){ /* Get the connection number and check that it is valid */

		if (s < '0' || s > '4' || cmd_buf[13] != ','){ /* Bad connection number or missing comma */
			cu_esp_txp_error();
			return;
		}
		
		s -= '0';
		if (esp_state.socks[s] != ESP_INVALID_SOCKET){ /* Socket is already in use */
			cu_esp_txp_error();
			return;
		}
		off = 2;
	}else if (cmd_buf[12] != '"'){ /* When not MUX, string should be "AT+CIPSTART="TCP"..", "AT+CIPSTART="UDP",..", or "AT+CIPSTART="SSL",..." */

		cu_esp_txp_error();
		return;
	}

	/* We are clear to use this connection number, or if !MUX none was given, continue checking format */
	sint32 type = 0;

	if (!strncmp((char*)&cmd_buf[3+9+off],"\"TCP\",",6)){ /* Open a TCP connection */

		type = ESP_PROTO_TCP;
	}else if (!strncmp((char*)&cmd_buf[3+9+off],"\"SSL\",",6)){ /* Open SSL connection */

		type = ESP_PROTO_SSL;
	}else if (!strncmp((char*)&cmd_buf[3+9+off],"\"UDP\",",6)){ /* Open a UDP "connection" */

		type = ESP_PROTO_UDP;
	}else{
		cu_esp_txp_error();
		return;				
	}
	
	esp_state.protocol[s] = type;
	/* Check the hostname given */
	char hostname[128+1];
	sint32 hlen = 0;
	sint32 i;
	for (i=16+off;i<(sizeof(hostname)-1)+16+off;i++){
		if (cmd_buf[3+i] == ','){
				hostname[i] = '\0'; /* TODO------------------------------ */
				break;
			}
			hostname[hlen++] = cmd_buf[3+i];
		}
	if (!hlen){
		cu_esp_txp_error();
		return;
	}
			
	hostname[hlen-1] = '\0';
//	sint32 port = cu_esp_atoi((char *)&cmd_buf[3+i+1]); /* 50697 */
					 
	/* hostname[i-1] = '\0'; remove trailing '"' */
//	i = cu_esp_connect(hostname,s,port,type);
i = 0;	
	if (!i){ /* Connection success */
		cu_esp_txp((const char*)"OK\r\nLinked\r\n");
		return;
	}else{ /* Connection failed(doesn't exist, server down, etc) */
		cu_esp_txp_error();
		return;
	}

				

}


void cu_esp_at_ipr(sint8 *cmd_buf){ /* DEPRECIATED, remove? For now just move the data over 4 and process as "AT+CIOBAUD" */
/*
	uint32 i=3+4;
	do{
		cmd_buf[i+4] = cmd_buf[4];
	}while (cmd_buf[i] != '\n');

	cu_esp_at_ciobaud(0);
*/
}


void cu_esp_at_cipclose(sint8 *cmd_buf){
	
	if (!(esp_state.state & ESP_MUX)){ /* Single connection mode? then there is only 1 possible command format */
	
		if (cmd_buf[11] != '\r' || cmd_buf[12] != '\n')
			cu_esp_txp_error();
		else
			cu_esp_txp((const char*)"CLOSED\r\n");
		return;

	}else if (cmd_buf[11] != '='){ /* Multiple connection mode */
		cu_esp_txp_error();
	}


	sint8 i = cmd_buf[12];

	if (i >= '0' && i < '4'){
		i -= '0';
		if (!(esp_state.state & ESP_MUX) && i > 0){
			/* TODO does it return error or just OK(since it would already be closed) */
			cu_esp_txp_error();
		}else{
			cu_esp_close_socket(i-'0');
			cu_esp_txp((const char*)"CLOSED\r\n");
		}
	}else if (i == '5' && (esp_state.state & ESP_MUX)){ /* Close all connections */
		for (uint32 i=0;i<5;i++)
			cu_esp_close_socket(i);
		cu_esp_txp((const char*)"CLOSED\r\n");
		
	}else{
		/* Bad connection number, TODO what about listen()?? */
	}

}


void cu_esp_at_cipstatus(sint8 *cmd_buf){
	
	if (!strncmp((const char *)&cmd_buf[12],"=?\r\n",4)){ /* This command does nothing? TODO check against other documentation */
		cu_esp_txp_ok();
		return;
	}
	
	if (cmd_buf[12] != '\r' && cmd_buf[13] != '\n'){
		cu_esp_txp_error();
		return;
	}

	cu_esp_txp((const char *)"status:");

	for (uint32 i=0;i<4;i++){
		if (esp_state.socks[i] == ESP_INVALID_SOCKET)
			continue;
	
		cu_esp_txp((const char *)"+CIPSTATUS:");
		cu_esp_txi(i);
	
		if (esp_state.protocol[i] == ESP_PROTO_UDP)
			cu_esp_txp((const char *)",\"UDP\",");
		else
			cu_esp_txp((const char *)",\"TCP\",");
	
		cu_esp_txp((const char *)"127.0.0.1,"); /* TODO print real IP address for connection */
		cu_esp_txp((const char *)"1000"); /* TODO print real port for connection */
		cu_esp_txp((const char *)"0"); /* TODO print real role(server or client) for this connection */
		cu_esp_txp((const char *)"\r\n");
	}
	cu_esp_txp_ok();
}


void cu_esp_at_cipserver(sint8 *cmd_buf){
 /* Note that this command is TCP only, to listen for UDP packets you just need to "AT+CIPSTART=0,"UDP",999" and have something send data to the port(connectionless) */

/*
1. Server can only be created when AT+CIPMUX=1
2. Server monitor will automatically be created when Server is created.
3. When a client is connected to the server, it will take up one connection?and be provided an ID
TODO*/

	char c = cmd_buf[3+11];

	if (cmd_buf[3+10] != '=' || c < '0' || c > '3' || cmd_buf[3+12] != ',' || cmd_buf[3+13] < '1' || cmd_buf[3+13] > '9'){ /* Bad format */
		cu_esp_txp_error();
		return;
	}
	
	sint32 p = cu_esp_atoi((char *)&cmd_buf[3+13]);
	
	if (!p || p > 65535){
		cu_esp_txp_error();
		return;
	}

	uint32 i=0;
	for (;i<5;i++){ /* Look for a free socket */

	}
	if (i > 3){ /* No free socket */
		cu_esp_txp_error();
		return;
	}
/*
		unsigned long block_mode = 1;
#ifdef _WIN32
		if (ioctlsocket(esp_state.socks[sock],FIONBIO,&block_mode) != NO_ERROR){
#else
		if (ioctl(esp_state.socks[sock],FIONBIO,&block_mode) != NO_ERROR){
#endif
			if (esp_state.debug_level > 0)	cu_esp_debug("Ioctl() failed to set non-blocking mode, error",GetLastError());
		return ESP_INVALID_SOCKET;
    }
	Listen(i);
*/
	cu_esp_close_socket(i);
/*
	i = CreateSocket(i,ESP_PROTO_TCP,p);
	sockaddr_in server;
	server.sin_family = AF_INET;
	server.sin_addr.s_addr = inet_addr("127.0.0.1");
	server.sin_port = htons(27015);
    if (bind(i,
             (SOCKADDR *) & service, sizeof (service)) == ESP_SOCKET_ERROR) {
        wprintf(L"bind failed with error: %ld\n", WSAGetLastError());
        cu_esp_close_socket(esp_state.listen_socket);
        WSACleanup();
        return 1;
    }

    // Listen for incoming connection requests. 
    // on the created socket 
    if (listen(esp_state.listen_socket, 1) == ESP_SOCKET_ERROR) {
        wprintf(L"listen failed with error: %ld\n", WSAGetLastError());
        closesocket(esp_state.listen_socket);
        WSACleanup();
        return;
    }
*/
	esp_state.server_timer = 1; /* This will start counting up until specified time limit("AT+CIPSTO") */
	cu_esp_txp_ok();
}


void cu_esp_at_cipmux(sint8 *cmd_buf){
 /* This mode can only be changed after all connections are disconnected. If server is started, reboot is required TODO */

	sint32 at_error = 0;
	if (!strncmp((char*)&cmd_buf[9],"?\r\n",3)){ /* Query only */

		if (esp_state.state & ESP_MUX)
			cu_esp_txp((const char*)"MUX is 1\r\n");
		else
			cu_esp_txp((const char*)"MUX is 0\r\n");
		return;

	}else if (cmd_buf[3+6] == '='){ /* Setting mode */
		if (!strncmp((char*)&cmd_buf[3+8],"\r\n",2)){ /* Properly terminated? */

			if (cmd_buf[3+7] == '0'){ /* Turn MUX off */

				esp_state.state &= ~ESP_MUX;
				sint32 s;
				for (s=1;s<4;s++) /* Only connection 0 is usable without MUX */
					cu_esp_close_socket(s);
				cu_esp_txp_ok();

			}else if (cmd_buf[3+7] == '1'){ /* Turn MUX on, 4 connections max */
					
				esp_state.state |= ESP_MUX;
				cu_esp_txp_ok();
				
			}else{ /* Error MUX not set */
				cu_esp_txp_error();
			}
		}else
			at_error = 1;
	}else
		at_error = 1;

	if (at_error){
		
	}
}


void cu_esp_at_bad_command(){

//	cmd_buf[sizeof(esp_state.cmd_buf)-1] = 0;
	cu_esp_txp((const char*)"this no fun\r\n"); /* It really says that.. */
	/* We need to eliminate this entire command now, including the /r/n(which do exist if we got here) */
}


void cu_esp_at_cwqap(sint8 *cmd_buf){

	if (!strncmp((char*)&cmd_buf[8],"?\r\n",3)){ /* Do something special in this case for some firmwares? */

	}else if (!strncmp((char*)&cmd_buf[8],"\r\n",2)){

		cu_esp_close_socket(ESP_ALL_CONNECTIONS);
		esp_state.state ^= ESP_AP_CONNECTED;
		cu_esp_txp_ok();
	}else /* Bad format */
		cu_esp_txp_error();
}


void cu_esp_at_gslp(sint8 *cmd_buf){

	if (cmd_buf[8] < '1' || cmd_buf[8] > '9'){

		cu_esp_txp_error();
		return;
	}
	sint32 i;
	for (i=0;i<sizeof(esp_state.cmd_buf);i++){ /* Terminate the string so Atoi works as expected */
		if (cmd_buf[i] == '\r'){
			cmd_buf[i] = 0;
			break;
		}
	}
	sint32 usec = cu_esp_atoi((char *)&esp_state.cmd_buf);
	/* if (usec > ?)usec = ?;  TODO - find out the limits on the real hardware */
	cu_esp_timed_stall(ESP_AT_MS_DELAY*usec);
}


void cu_esp_at_cwlif(sint8 *cmd_buf){ /* https://github.com/espressif/esp_AT/wiki/CWLIF */

	cu_esp_timed_stall(ESP_AT_OK_DELAY);
	cu_esp_txp_ok();
}


void cu_esp_at_cwdhcp(sint8 *cmd_buf){ /* https://github.com/espressif/esp_AT/wiki/CWDHCP we fake this */

	cu_esp_timed_stall(ESP_AT_OK_DELAY);
	cu_esp_txp_ok();
}


uint32 cu_esp_verify_mac_string(uint32 off){ /* Pass the offset to the first '"' at the start of the command string */
/*
	if (cmd_buf[off] != '"' || cmd_buf[off+12+5] != '"')
		return 1;
	
	for (uint32 i=off+1;i<off+12+5;i+=3){
		char c = cmd_buf[i];
		if (c < '0' || (c > '9' && c < 'A') || (c < 'a' && c > 'F') || c > 'F')
			return 0;

		c = cmd_buf[i+1];
		if (c < '0' || (c > '9' && c < 'A') || (c < 'a' && c > 'F') || c > 'F')
			return 0;

		if (i <= off+12+3 && cmd_buf[i+2] != ':')
			return 0;
	}
*/
	return 0;
}


void cu_esp_save_station_mac(sint8 *cmd_buf){

}


void cu_esp_at_cipstamac(sint8 *cmd_buf){ /* https://github.com/espressif/esp_AT/wiki/CIPSTAMAC */

	if (!strncmp((const char*)&cmd_buf[12],"?\r\n",3)){ /* Query only */

		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp("+CIPSTAMAC:");
		cu_esp_txp((char *)esp_state.station_mac);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();

	}else{
		if (!cu_esp_verify_mac_string(13)){
			cu_esp_txp_error();
			return;
		}
		cmd_buf[14+12+5] = '\0'; /* Overwrite last '"' and make it into a proper string */
		strcpy((char *)&cmd_buf[14],(char *)esp_state.station_mac);
		
	}
}


void cu_esp_at_cipapmac(sint8 *cmd_buf){ /* https://github.com/espressif/esp_AT/wiki/CIPAPMAC */

	if (!strncmp((const char*)&cmd_buf[11],"?\r\n",3)){ /* Query only */

		/* cu_esp_timed_stall(ESP_AT_OK_DELAY); */
		cu_esp_txp("+CIPAPMAC:\"");
		cu_esp_txp((char *)esp_state.soft_ap_mac);
		cu_esp_txp("\"\r\n");
		cu_esp_txp_ok();

	}else{

		if (!cu_esp_verify_mac_string(12)){
			cu_esp_txp_error();
			return;
		}
		cmd_buf[13+12+5] = '\0'; /* Overwrite last " and make it into a proper string */
		strcpy((char *)&cmd_buf[13],(char *)esp_state.soft_ap_mac);
	}
}


void cu_esp_at_cipsta(sint8 *cmd_buf){ /* https://github.com/espressif/esp_AT/wiki/CIPSTA */

	if (!strncmp((const char*)&cmd_buf[9],"?\r\n",3)){ /* Query only */

		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp("+CIPSTA:");
		cu_esp_txp((char *)esp_state.station_ip);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();

	}else{

		if (!cu_esp_verify_mac_string(10)){
			cu_esp_txp_error();
			return;
		}
		cmd_buf[11+12+5] = '\0'; /* Overwrite last " and make it into a proper string */
		strcpy((char *)&cmd_buf[11],(char *)esp_state.station_ip);
	}
}


void cu_esp_at_cipap(sint8 *cmd_buf){ /* https://github.com/espressif/esp_AT/wiki/CIPAP */

	if (!strncmp((const char*)&cmd_buf[8],"?\r\n",3)){ /* Query only */

		/* if (esp_state.debug_level > 0)	cu_esp_debug("AT+CIPAP query only\n",0); */
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp("+CIPAP:");
		cu_esp_txp((char *)esp_state.soft_ap_ip);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
	}else{

		if (!cu_esp_verify_mac_string(10)){
			cu_esp_txp_error();
			return;
		}
		cmd_buf[10+12+5] = '\0'; /* Overwrite last '"' and make it into a proper string */
		strcpy((char *)&cmd_buf[10],(char *)esp_state.soft_ap_ip);
	}
}


void cu_esp_at_cipsto(sint8 *cmd_buf){ /* https://github.com/espressif/esp_AT/wiki/CIPSTO */
	/* Server timeout, range 0~7200 seconds */
	/* If 0, will never timeout */

	if (!strncmp((const char*)&cmd_buf[9],"?\r\n",3)){ /* Query only */

		cu_esp_txp("+CIPSTO:");
		cu_esp_txi(esp_state.server_timeout);
		cu_esp_txp("\r\n");
	}else{
		uint32 val = cu_esp_atoi((char *)&cmd_buf[10]);
		if (val > 7200)
			cu_esp_txp_error();
		else{
			esp_state.server_timeout = val;
			cu_esp_txp_ok();
		}
	}
}


void cu_esp_at_cifsr(sint8 *cmd_buf){ /* https://github.com/espressif/esp_AT/wiki/CIFSR */

	/* TODO DO SOFTAP, OR NO IP IF NOT CONNECTED */
	cu_esp_txp("+CIFSR:");
	cu_esp_txp((char *)esp_state.wifi_ip);
	cu_esp_txp_ok();
}


void cu_esp_at_uart(sint8 *cmd_buf){ /* also "AT+UART_CUR" and "AT+UART_DEF" */
cu_esp_txp_ok(); //HACK
return;
//	uint32 b = Atoi((char *)&cmd_buf[8]);
	uint32 i=0;
	for (i=0;i<10;i++){
		if (cmd_buf[8+i] < '0' || cmd_buf[8+i] > '9')
			break;
	}
	if (i == 10 || cmd_buf[8+i] != ','){
		cu_esp_txp_error();
		return;
	}

/*	for (i=0;i<sizeof(SupportedBaudRates);i++){
		
	}*/

}


void cu_esp_at_rfpower(sint8 *cmd_buf){
	/* Range 0 ~ 82, unit:0.25dBm */
	if (0 && !strncmp((char*)&cmd_buf[3+7],"?\r\n",3)){ /* query only...not supported on real hardware? */
		cu_esp_txp("+RFPOWER:\"");
		cu_esp_txi(esp_state.rf_power);
		cu_esp_txp("\"\r\n");

	}else{ /* Set */
		char c1 = cmd_buf[3+8];
		char c2 = cmd_buf[3+9];
		char c3 = cmd_buf[3+10];

		if (cmd_buf[3+7] != '=' || c1 < '0' || c1 > '9' || (c2 != '\r' && (c2 < '0' || c2 > '9')) || (c2 == '\r' && c3 != '\n')){ 
			cu_esp_txp_error();
			return;
		}

		int p = cmd_buf[3+8] - '0';
		if (cmd_buf[3+9] != '\r')
			p += cmd_buf[3+9]-'0';
		
		if (p > 82){ /* out of range */
			cu_esp_txp_error();
			return;
		}

		esp_state.rf_power = p;
	}
	
	cu_esp_txp_ok();
}


void cu_esp_at_RFVDD(sint8 *cmd_buf){


}


void cu_esp_reset_factory(){

	esp_state.default_baud_divisor = 185; /* 9600 baud */

	memset(esp_state.soft_ap_name,'\0',sizeof(esp_state.soft_ap_name));
	sprintf((char *)esp_state.soft_ap_name,"Uzem SoftAP");
		
	memset(esp_state.soft_ap_pass,'\0',sizeof(esp_state.soft_ap_pass));
	sprintf((char *)esp_state.soft_ap_pass,"password");
		
	memset(esp_state.soft_ap_mac,'\0',sizeof(esp_state.soft_ap_mac));
	sprintf((char *)esp_state.soft_ap_mac,"ec:44:4a:67:cb:d8");
		
	memset(esp_state.soft_ap_ip,'\0',sizeof(esp_state.soft_ap_ip));
	sprintf((char *)esp_state.soft_ap_ip,"10.0.0.1");

	memset(esp_state.wifi_name,'\0',sizeof(esp_state.wifi_name));
	sprintf((char *)esp_state.wifi_name,"Uzem Wifi");

	memset(esp_state.wifi_pass,'\0',sizeof(esp_state.wifi_pass));
	sprintf((char *)esp_state.wifi_pass,"password");

	memset(esp_state.wifi_mac,'\0',sizeof(esp_state.wifi_mac));
	sprintf((char *)esp_state.wifi_mac,"ec:44:4a:67:cb:d8");

	memset(esp_state.wifi_ip,'\0',sizeof(esp_state.wifi_ip));
	sprintf((char *)esp_state.wifi_ip,"10.0.0.1");
}


void cu_esp_at_restore(sint8 *cmd_buf){
	
	cu_esp_reset_factory();
	cu_esp_save_config();
	cu_esp_txp_ok();
	cu_esp_at_rst();
}


void cu_esp_at_cipdinfo(sint8 *cmd_buf){

	if (0 && !strncmp((char*)&cmd_buf[3+8],"?\r\n",3)){ /* Query only...not supported on real hardware? */
		cu_esp_txp("+CIPDINFO:");
		cu_esp_txi((esp_state.state & ESP_CIPDINFO)?1:0);
		cu_esp_txp("\r\n");
	}else if (cmd_buf[3+8] == '=' && (cmd_buf[3+9] == '0' || cmd_buf[3+9] == '1') && cmd_buf[3+10] == '\r' && cmd_buf[3+11] == '\n'){
		
		if (cmd_buf[3+9] == '0')
			esp_state.state &= ~ESP_CIPDINFO;
		else
			esp_state.state |= ESP_CIPDINFO;
		cu_esp_txp_ok();
	}else
		cu_esp_txp_error();

}

void cu_esp_at_ping(sint8 *cmd_buf){

/*
    for (loop=0;loop < 10; loop++)
    {
        int len=sizeof(r_addr);
        if ( recvfrom(sd, &pckt, sizeof(pckt), 0, (struct sockaddr*)&r_addr, &len) > 0 )
        {
            return 0;
        }
        bzero(&pckt, sizeof(pckt));
        pckt.hdr.type = ICMP_ECHO;
        pckt.hdr.un.echo.id = pid;
        for ( i = 0; i < sizeof(pckt.msg)-1; i++ )
            pckt.msg[i] = i+'0';
        pckt.msg[i] = 0;
        pckt.hdr.un.echo.sequence = cnt++;
        pckt.hdr.checksum = checksum(&pckt, sizeof(pckt));
        if ( sendto(sd, &pckt, sizeof(pckt), 0, (struct sockaddr*)addr, sizeof(*addr)) <= 0 )
            perror("sendto");
        usleep(300000);
    }
    return 1;
*/
}


void cu_esp_at_cwautoconn(sint8 *cmd_buf){

	if (0 && !strncmp((char*)&cmd_buf[3+10],"?\r\n",3)){ /* Query only...not supported on real hardware? */
		cu_esp_txp("+CWAUTOCONN:");
		cu_esp_txi((esp_state.state & ESP_AUTOCONNECT)?1:0);
		cu_esp_txp("\r\n");
	}else if (cmd_buf[3+10] == '=' && (cmd_buf[3+11] == '0' || cmd_buf[3+11] == '1') && cmd_buf[3+12] == '\r' && cmd_buf[3+13] == '\n'){
		if (cmd_buf[3+11] == '0')
			esp_state.state &= ~ESP_AUTOCONNECT;
		else
			esp_state.state |= ESP_AUTOCONNECT;
		cu_esp_txp_ok();
	}else
		cu_esp_txp_error();
}


void cu_esp_save_translink(){

}

void cu_esp_at_save_translink(sint8 *cmd_buf){

	sint8 host[160];
	sint32 i,j;
	for (i=20;i<20+128;i++){
		if (cmd_buf[i] == '"')
			break;
		host[i-20] = cmd_buf[i];
		host[(i-20)+1] = '\0';
	}

	char c1 = cmd_buf[17]; /* 1 or 0, start unvarnished or not */
	char c2 = cmd_buf[i];
	char c3 = cmd_buf[i+1];

	/* "AT+SAVETRANSLINK=1,"uzebox.net",5800,"TCP"\r\n */

	int port = cu_esp_atoi((char *)&cmd_buf[i+3]); /* Get the port number */
	
	if (c2 != '"' || c3 != ',' || (c1 != '0' && c1 != '1') || cmd_buf[18] != ',' || cmd_buf[19] != '"' || port < 1 || port > 65535){
		cu_esp_txp_error();
		return;
	}

	for (j=i+3;j<i+3+6;j++){ /* Make sure the port number is followed by ," */
		if (cmd_buf[j] == ',' && cmd_buf[j+1] == '"')
			break;
	}
	
	if (j == i+3+6 || cmd_buf[j+5] != '"' || cmd_buf[j+6] != '\r' || cmd_buf[j+7] != '\n'){
		cu_esp_txp_error();
		return;
	}

	sint32 proto = 0;

	if (!strncmp((const char *)&cmd_buf[j+2],"TCP",3)){
		proto = 0;		
	}else if (!strncmp((const char *)&cmd_buf[j+2],"UDP",3)){
		proto = 1;
	}else{
		cu_esp_txp_error();
		return;
	}

	esp_state.translink_proto = (proto == 0)?ESP_PROTO_TCP:ESP_PROTO_UDP;
	strcpy((char *)esp_state.translink_host,(char *)host);
	esp_state.translink_port = port;
	cu_esp_save_translink();		
	cu_esp_txp_ok();
}

void cu_esp_at_cipbufreset(sint8 *cmd_buf){
	/* Fails if not all segments are sent yet or no connection */		
	sint32 connection = 255;

	if (!(esp_state.state & ESP_MUX)){ /* Single mode */
		if (!strncmp((const char *)&cmd_buf[14],"\r\n",2))
			connection = 0;

	}else{ /* Multiple connection mode */
		if (!strncmp((const char *)&cmd_buf[16],"\r\n",2)){
			if (cmd_buf[15] > '0' && cmd_buf[13] < '9')
				connection = (cmd_buf[13]-'0')+1;
		}
	}
	
	if (connection == 255)
		cu_esp_txp_error();
	else{
		/* TCPSegID[connection] = 0; */
		cu_esp_txp_ok();
	}
}

void cu_esp_at_cipcheckseq(sint8 *cmd_buf){
	cu_esp_at_bad_command();
}

void cu_esp_at_cipbufstatus(sint8 *cmd_buf){
	cu_esp_at_bad_command();
}

void cu_esp_at_cipsendBUF(sint8 *cmd_buf){
	/* TCPSendBuf[] = ... */
}

void cu_esp_at_sendex(sint8 *cmd_buf){
	cu_esp_at_bad_command();
}


void cu_esp_at_cwstartsmart(sint8 *cmd_buf){
	esp_state.state |= ~ESP_SMARTCONFIG_ACTIVE;
}


void cu_esp_at_cwstopsmart(sint8 *cmd_buf){
	esp_state.state &= ~ESP_SMARTCONFIG_ACTIVE;
}


void cu_esp_at_ciupdate(sint8 *cmd_buf){ /* https://github.com/espressif/esp_AT/wiki/CIUPDATE */

	cu_esp_timed_stall(ESP_UZEBOX_CORE_FREQUENCY/4);
	cu_esp_txp("1: found server\n");
	cu_esp_timed_stall(ESP_UZEBOX_CORE_FREQUENCY/10);
	cu_esp_txp("2: connect server\n");
	cu_esp_timed_stall(ESP_UZEBOX_CORE_FREQUENCY/8);
	cu_esp_txp("3: got edition\n");
	cu_esp_timed_stall(ESP_UZEBOX_CORE_FREQUENCY/10);
	cu_esp_txp("4: start update\n");
	cu_esp_timed_stall(ESP_UZEBOX_CORE_FREQUENCY*5); /* Fake writing new version to flash... */
	cu_esp_at_rst();
}


void cu_esp_at_rst(sint8 *cmd_buf){

	esp_state.state &= ~ESP_DID_FIRST_TICK; /* Module will reset as soon as the main tick iterates */
	esp_state.wifi_timer = 1; /* Now the module will take a bit to reconnect to the Wifi AP */
	/* esp_state.wifi_delay = ESP_at_cwjap_DELAY;//+((rand()%1000)*ESP_AT_MS_DELAY); */
}


void cu_esp_at_gmr(){

	//cu_esp_timed_stall(ESP_AT_OK_DELAY);
	cu_esp_txp(at_gmr_string);
}


void cu_esp_at_ciobaud(sint8 *cmd_buf){

	uint32 new_divisor = atoi((char*)&cmd_buf[11]);
	/* http://wormfood.net/avrbaudcalc.php?bitrate=&clock=28.63636&databits=8 */


	switch(new_divisor){
		case 4800:
		esp_state.baud_divisor = 372;
		break;

		case 9600:
		esp_state.baud_divisor = 185;
		break;
		
		case 14400:
		esp_state.baud_divisor = 124;
		break;

		case 19200:
		esp_state.baud_divisor = 92;
		break;

		case 28800:
		esp_state.baud_divisor = 61;
		break;

		case 38400:
		esp_state.baud_divisor = 46;
		break;

		case 57600:
		esp_state.baud_divisor = 30;
		break;

		case 76800:
		esp_state.baud_divisor = 22;
		break;

		case	115200:
		esp_state.baud_divisor = 15;
		break;

		case 230400:
		esp_state.baud_divisor = 7;
		break;

		default:
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp_error();
		return;
		break;
	};

	cu_esp_timed_stall(ESP_AT_OK_DELAY);
	cu_esp_txp_ok();
}


void cu_esp_process_at(sint8 *cmd_buf){ /* this is only called after it has been determined there is something ending with \r\n, and has been string terminated */

printf("PROCESS AT [%s]\n", cmd_buf);

	if (strncmp((char*)cmd_buf, "AT+", 3)){ /* No way an AT+X command has been formed */

		if(cmd_buf[0] != 'A' || cmd_buf[1] != 'T'){ /* command is terminated, but doesn't start with AT */
			cu_esp_txp_error();
			return;
		}
		if (!strncmp((char*)cmd_buf,"ATE",3)){ /* Check special case for echo on/off */

			cu_esp_at_ate(cmd_buf);
			return;

		}else if (!strncmp((char*)cmd_buf,"AT\r\n",4)){ /* Check special case for AT */

			cu_esp_at();
			return;

		}
		cu_esp_at_bad_command();//something else?
		return;
	}

	/* To get here we know the buffer starts with "AT+" */

	if (cmd_buf[3] == 'C'){ /* "AT+C.." */
		
		if (cmd_buf[4] == 'I'){ /* "AT+CI.." */

			if(cmd_buf[5] == 'P'){ /* "AT+CIP.." */
			
				if (!strncmp((char*)&cmd_buf[6],"SEND",4)) /* AT+CIPSEND or AT+CIPSENDEX or AT+CIPSENDBUF */
					cu_esp_at_cipsend(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"BUFRESET",8)) /* AT+CIPBUFRESET */
					cu_esp_at_cipbufreset(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"BUFSTATUS",9)) /* AT+CIPBUFSTATUS */
					cu_esp_at_cipbufstatus(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"START=",6)) /* AT+CIPSTART */
					cu_esp_at_cipstart(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"CLOSE",5)) /* AT+CIPCLOSE */
					cu_esp_at_cipclose(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"MODE=",5)) /* AT+CIPMODE */
					cu_esp_at_cipmode(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"STATUS\r\n",8)) /* AT+CIPSTATUS */
					cu_esp_at_cipstatus(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"CHECKSEQ",8)) /* AT+CIPCHECKSEQ */
					cu_esp_at_cipbufcheckseq(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"RECVMODE",8)) /* AT+CIPRECVMODE */
					cu_esp_at_cipbufrecvmode(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"RECVDATA",8)) /* AT+CIPRECVDATA */
					cu_esp_at_cipbufrecvdata(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"RECVLEN",7)) /* AT+CIPRECVLEN */
					cu_esp_at_cipbufrecvlen(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"SERVER=",7)) /* AT+CIPSERVER */
					cu_esp_at_cipserver(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"MUX",3)) /* AT+CIPMUX */
					cu_esp_at_cipmux(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"STAMAC",6)) /* AT+CIPSTAMAC */
					cu_esp_at_cipstamac(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"STA",3)) /* AT+CIPSTA */
					cu_esp_at_cipsta(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"APMAC",5)) /* AT+CIPAPMAC */
					cu_esp_at_cipapmac(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"AP",2)) /* AT+CIPAP */
					cu_esp_at_cipap(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"SERVERMAXCONN",13)) /* AT+CIPSERVERMAXCONN */
					cu_esp_at_cipservermaxconn(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"SERVER",6)) /* AT+CIPSERVER */
					cu_esp_at_cipserver(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"STO",3)) /* AT+CIPSTO */
					cu_esp_at_cipsto(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"DINFO",5)) /* AT+CIPDINFO */
					cu_esp_at_cipdinfo(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"DOMAIN",6)) /* AT+CIPDOMAIN */
					cu_esp_at_cipdomain(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"SSLSIZE",7)) /* AT+CIPSSLSIZE */
					cu_esp_at_cipsslsize(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"SSLCONF",7)) /* AT+CIPSSLCONF */
					cu_esp_at_cipsslconf(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"DNS",3)) /* AT+CIPDNS */
					cu_esp_at_cipservermaxconn(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"SNTPCFG",7)) /* AT+CIPSNTPCFG */
					cu_esp_at_cipsntpcfg(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[6],"SNTPTIME",8)) /* AT+CIPSNTPTIME */
					cu_esp_at_cipsntptime(cmd_buf);
				else
					cu_esp_at_bad_command();
			}else{ /* "AT+CI.." !"AT+CIP" */
				if (!strncmp((char*)&cmd_buf[5],"FSR",3)) /* AT+CIFSR */
					cu_esp_at_cifsr(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[5],"OBAUD=",6)) /* AT+CIOBAUD(depreciated?) */
					cu_esp_at_ciobaud(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[5],"UPDATE",6)) /* AT+CIUPDATE */
					cu_esp_at_ciupdate(cmd_buf);
				else
					cu_esp_at_bad_command();
			}
		
		}else if (cmd_buf[4] == 'W'){ /* "AT+CW.." */

			if (!strncmp((char*)&cmd_buf[5],"QAP",3)) /* quit/disconnect from the AP */
				cu_esp_at_cwqap(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5],"LAPOPT",6)) /* AT+CWLAPOPT */
				cu_esp_at_cwlapopt(cmd_buf);
			else if (!strncmp((char*)&cmd_buf[5],"LAP",3)) /* AT+CWLAP */
				cu_esp_at_cwlap(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5],"LIF\r\n",5)) /* AT+CWLIF */
				cu_esp_at_cwlif(cmd_buf);
			else if (!strncmp((char*)&cmd_buf[5],"SAP",3)) /* AT+CWSAP */
				cu_esp_at_cwsap(cmd_buf);
			else if (!strncmp((char*)&cmd_buf[5],"JAP",3)) /* AT+CWJAP */
				cu_esp_at_cwjap(cmd_buf);
			else if (!strncmp((char*)&cmd_buf[5],"MODE",4)) /* AT+CWMODE */
				cu_esp_at_cwmode(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5],"DHCPS",5)) /* AT+CWDHCPS*/
				cu_esp_at_cwlapopt(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5],"DHCP",4)) /* AT+CWDHCP */
				cu_esp_at_cwdhcp(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5],"AUTOCONN=",9)) /* AT+CWAUTOCONN*/
				cu_esp_at_cwautoconn(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5],"STARTSMART",10)) /* AT+CWSTARTSMART */
				cu_esp_at_cwstartsmart(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5],"STOPSMART",9)) /* AT+CWSTOPSMART */
				cu_esp_at_cwstopsmart(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5],"STARTDISCOVER",13)) /* AT+CWSTARTDISCOVER */
				cu_esp_at_cwstartdiscover(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5],"STOPDISCOVER",12)) /* AT+CWSTOPDISCOVER */
				cu_esp_at_cwstopdiscover(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5],"HOSTNAME",8)) /* AT+CWHOSTNAME */
				cu_esp_at_cwhostname(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5],"COUNTRY",7)) /* AT+CWCOUNTRY */
				cu_esp_at_cwlapopt(cmd_buf);
			else
				cu_esp_at_bad_command();
		}else
			cu_esp_at_bad_command();
	
	}else{ /* "AT+.." !"AT+C.." */
		if(cmd_buf[3] == 'S'){ /* AT+S.. */ 
			if(cmd_buf[4] == 'Y'){ /* AT+SY.. */
				if (!strncmp((char*)&cmd_buf[5],"YSRAM",5)) /* AT+SYSRAM */
					cu_esp_at_sysram(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[5],"YSADC",5)) /* AT+SYSADC */
					cu_esp_at_sysadc(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[5],"YSIOSETCFG",10)) /* AT+SYSIOSETCFG */
					cu_esp_at_sysiosetcfg(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[5],"YSIOGETCFG",10)) /* AT+SYSIOGETCFG */
					cu_esp_at_sysiogetcfg(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[5],"YSGPIODIR",9)) /* AT+SYSGPIODIR */
					cu_esp_at_sysgpiodir(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[5],"YSGPIOWRITE",11)) /* AT+SYSGPIOWRITE */
					cu_esp_at_sysgpiowrite(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[5],"YSGPIOREAD",10)) /* AT+SYSGPIOREAD */
					cu_esp_at_sysgpioread(cmd_buf);
				else if (!strncmp((char*)&cmd_buf[5],"YSMSG_",6)) /* AT+SYSMSG_CUR or AT+SYSMSG_DEF */
					cu_esp_at_sysmsg(cmd_buf);
				else
					cu_esp_at_bad_command();
			}else{ /* "AT+S.." !"AT+SY.." */
				if(!strncmp((char*)&cmd_buf[4],"LEEP",4)) /* AT+SLEEP */
					cu_esp_at_sleep(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[4],"AVETRANSLINK=",13)) /* AT+SAVETRANSLINK */
					cu_esp_at_savetranslink(cmd_buf);
				else
					cu_esp_at_bad_command();
			}
		}else{ /* "AT+.." !"AT+S.." */
			if (!strncmp((char*)&cmd_buf[3],"GMR\r\n",5)) /* Get firmware version, no arguments possible */
				cu_esp_at_gmr();
			else if (!strncmp((char*)&cmd_buf[3],"IPR=",4)) /* Change baud rate(depreciated?) */
				cu_esp_at_ipr(cmd_buf);
			else if (!strncmp((char*)&cmd_buf[3],"UART",4)) /* Change baud rate(depreciated?) */
				cu_esp_at_uart(cmd_buf);
			else if (!strncmp((char*)&cmd_buf[3],"GSLP=",5)) /* Go to deep sleep(milliseconds) */
				cu_esp_at_gslp(cmd_buf);
			else if (!strncmp((char*)&cmd_buf[3],"RST\r\n",5)) /* Reset module, no arguments allowed */
				cu_esp_at_rst(cmd_buf);
			else if (!strncmp((char*)&cmd_buf[3],"WAKEUPGPIO=",11)) /* */
				cu_esp_at_wakeupgpio(cmd_buf);
			else if (!strncmp((char*)&cmd_buf[3],"RFPOWER=",8)) /* */
				cu_esp_at_rfpower(cmd_buf);
			else if (!strncmp((char*)&cmd_buf[3],"RFVDD",5)) /* */
				cu_esp_at_rfvdd(cmd_buf);
			else if (!strncmp((char*)&cmd_buf[3],"WPS=",4)) /* */
				cu_esp_at_wps(cmd_buf);
			else if (!strncmp((char*)&cmd_buf[3],"MDNS=",5)) /* */
				cu_esp_at_mdns(cmd_buf);
			else if (!strncmp((char*)&cmd_buf[3],"PING=",5)) /* */
				cu_esp_at_ping(cmd_buf);
			else if (!strncmp((char*)&cmd_buf[3],"HOSTSERIAL\r\n",12)){ /* Emulator only, use host serial port */
			
			}else if(!strncmp((char*)&cmd_buf[3],"RESTORE\r\n",9)){ /* UART Restore */
				cu_esp_at_restore(cmd_buf);
			}else{ /* If we get here, we did receive an "AT+" and the ending "\r\n", but the command doesn't fit anything */
				cu_esp_at_bad_command(); /* literally says:"this no fun.." */
			}
		}
	}
}


void cu_esp_process_ipd(){ /* Get network data, put it to Tx */

	sint32 i,num_bytes;
	for (i=0;i<4;i++){

		if (esp_state.socks[i] == ESP_INVALID_SOCKET) /* MUX is automatically handled by this mechanism */
			continue;

		/* Recv() automatically handles UDP or TCP...TODO */
		if ( (num_bytes = cu_esp_net_recv(i,(char *)&esp_state.rx_packet,sizeof(esp_state.rx_packet),0)) == ESP_SOCKET_ERROR){ /* No data is available or socket error */
			if (cu_esp_net_last_error() != ESP_WOULD_BLOCK){ /* Error, disconnected? */
				/*if (esp_state.debug_level > 0)	cu_esp_debug("recv socket error",GetLastError()); */
				if (esp_state.state & ESP_MUX){
					cu_esp_txp((const char*)"CLOSED ");
					cu_esp_txi(i); /* Connection number */
					cu_esp_txp((const char*)"\r\n");
				}else
					cu_esp_txp((const char*)"CLOSED\r\n");
				cu_esp_close_socket(i);
			}
			continue;
		}

		esp_state.rx_packet[num_bytes] = '\0';
		if (esp_state.rx_await_time){ /* Unvarnished mode, sent it right away */
			printf("Got unvarnished:%s\n",esp_state.rx_packet);
			sint32 j;
			for (j=0;j<num_bytes;j++)
				esp_state.tx_buf[esp_state.tx_buf_pos++] = esp_state.rx_packet[j];
			/* TODO avoid buffer overflow ;) */
			return;
		}
		

		/* Got a packet, with num_bytes length, buffer it and send it when possible */
				
		/*if (esp_state.debug_level > 0)	cu_esp_debug("Got packet, num bytes:",num_bytes); */
		char header_buffer[32];
		uint32 t;
		uint32 poff = 0;	

		while (num_bytes){ /* Send all the data in UART frames of 256 bytes or less */
			
			t = num_bytes;
			if (t > 256)
			t = 256;

			while (t+esp_state.tx_buf_pos >= sizeof(esp_state.tx_buf)-18){ /* Wait for space if required */
				printf("-");
				cu_esp_timed_stall(0);
			}


			/* TODO CHECK ALL BUFFER SIZES ARE LARGE ENOUGH FOR LARGEST PACKET(THEY AREN'T...) */
			if (esp_state.state & ESP_MUX)
				sprintf(header_buffer,"+IPD,%d,%d:",i,t);
			else /* Single connection mode */
				sprintf(header_buffer,"+IPD,%d:",t);
			cu_esp_txp(header_buffer);

			uint32 k;
			for (k=0;k<t;k++)
				esp_state.tx_buf[esp_state.tx_buf_pos++] = esp_state.rx_packet[poff++];

			if (num_bytes >= 256)
				num_bytes -= 256;
			else{
				/* cu_esp_txp((const char *)"\r\n"); */
				break;
			}
		}
	} /* for */


	/* If server mode is active, listen for an incoming connection */
	if (esp_state.server_timer){

//		i = accept(esp_state.socks[4]);
//		if (i == -1){ /* Some error, most likely nothing is trying to connect on a non-blocking socket */
//			if (GetLastError() != ESP_WOULD_BLOCK){ /* It is an actual error */
//				cu_esp_close_socket(4);
//				/* TODO what do do, silent error? */
//				return;
//			}
//		}

	}

	
}

void cu_esp_debug(const char *s, sint32 arg){

		printf("UART cu_esp_debug:%s:%d\n\n",s,arg);
}


void cu_esp_debug2(const char *s1, const char *s2, sint32 arg1, sint32 arg2){

	printf("\t-esp_cu_esp_debug:%s:%u, %s:%u\n",s1,arg1,s2,arg2);
}

void cu_esp_debugc(const char *s, char c){

	if (c == '\r')
		printf("\t-cu_esp_debug:%s:\\r\n",s);
	else if (c == '\n')
		printf("\t-cu_esp_debug:%s:\\n\n",s);
	else
		printf("\t-cu_esp_debug:%s:%c\n",s,c);
}


auint cu_esp_load_config(){

	esp_state.flash_dirty = 0;
	auint ret = 0;

	FILE *f = fopen("esp.ini","rb");
	if (f == NULL){
		cu_esp_debug("\nesp.ini settings file does not exist",0);
		f = fopen("esp.ini","wb");
		if (f == NULL)
			cu_esp_debug("Failed to create esp.ini, settings will not be saved",0);
		else
			cu_esp_debug("Created esp.ini settings file",0);
		fclose(f);

		cu_esp_reset_factory();
		cu_esp_save_config();

	}else{
		ret = fread(esp_state.soft_ap_name,1,sizeof(esp_state.soft_ap_name),f);
		ret = fread(esp_state.soft_ap_pass,1,sizeof(esp_state.soft_ap_pass),f);
		ret = fread(esp_state.soft_ap_mac,1,sizeof(esp_state.soft_ap_mac),f);
		ret = fread(esp_state.soft_ap_ip,1,sizeof(esp_state.soft_ap_ip),f);

		ret = fread(esp_state.wifi_name,1,sizeof(esp_state.wifi_name),f);
		ret = fread(esp_state.wifi_pass,1,sizeof(esp_state.wifi_pass),f);
		ret = fread(esp_state.wifi_mac,1,sizeof(esp_state.wifi_mac),f);
		ret = fread(esp_state.wifi_ip,1,sizeof(esp_state.wifi_ip),f);

		esp_state.default_baud_divisor = fgetc(f);

		if (esp_state.state & ESP_DID_FIRST_TICK){
			printf("\nesp.ini configuration loaded\n");
			printf("Wifi SSID:\"%s\"\n",esp_state.wifi_name);
			printf("esp_state.wifi_pass:\"%s\"\n",esp_state.wifi_pass);
			printf("esp_state.wifi_mac:\"%s\"\n",esp_state.wifi_mac);
			printf("esp_state.wifi_ip:\"%s\"\n",esp_state.wifi_ip);

			printf("SoftAP SSID:\"%s\"\n",esp_state.soft_ap_name);
			printf("esp_state.soft_ap_pass:\"%s\"\n",esp_state.soft_ap_pass);
			printf("esp_state.soft_ap_mac:\"%s\"\n",esp_state.soft_ap_mac);
			printf("esp_state.soft_ap_ip:\"%s\"\n",esp_state.soft_ap_ip);
			printf("Default Baud Divisor:%d\n",esp_state.default_baud_divisor);

		}
		fclose(f);
	}
	return ret;
}


void cu_esp_save_config(){

	esp_state.flash_dirty = 0;

	FILE *f = fopen("esp.ini","wb");
	if (f == NULL){
	/*	cu_esp_debug("Can't open esp.ini to save settings",0); */
		return;
	}

		fwrite(esp_state.soft_ap_name,1,sizeof(esp_state.soft_ap_name),f);
		fwrite(esp_state.soft_ap_pass,1,sizeof(esp_state.soft_ap_pass),f);
		fwrite(esp_state.soft_ap_mac,1,sizeof(esp_state.soft_ap_mac),f);
		fwrite(esp_state.soft_ap_ip,1,sizeof(esp_state.soft_ap_ip),f);


		fwrite(esp_state.wifi_name,1,sizeof(esp_state.wifi_name),f);
		fwrite(esp_state.wifi_pass,1,sizeof(esp_state.wifi_pass),f);
		fwrite(esp_state.wifi_mac,1,sizeof(esp_state.wifi_mac),f);
		fwrite(esp_state.wifi_ip,1,sizeof(esp_state.wifi_ip),f);

		fputc(esp_state.default_baud_divisor,f);
	fclose(f);

}


sint32 cu_esp_net_connect(const char *hostname, uint32 sock, sint32 port, sint32 type){

	/* if (esp_state.debug_level > 0)	cu_esp_debug("Connect():",sock); */

	/*LPHOSTENT hostEntry;
	hostEntry = gethostbyname(hostname);
	if (!hostEntry){
		if (esp_state.debug_level > 0){
			cu_esp_debug("gethostbyname() failed",0);
			cu_esp_debug(hostname,port);
			cu_esp_debug2("socket system returns error",NULL,GetLastError(),0);
		}
		return ESP_INVALID_SOCKET;
	}
*/
	esp_state.socks[sock] = socket(AF_INET,(type & ESP_PROTO_TCP)?SOCK_STREAM:SOCK_DGRAM,(type & ESP_PROTO_TCP)?IPPROTO_TCP:0);

	if (esp_state.socks[sock] == ESP_INVALID_SOCKET){
		/* if (esp_state.debug_level > 0)	cu_esp_debug("Failed to create socket",0); */
		return ESP_INVALID_SOCKET;
	}
	/* if (esp_state.debug_level > 0)	cu_esp_debug("Found host address",0); */

	esp_state.sock_info[sock].sin_family = AF_INET;
	esp_state.sock_info[sock].sin_addr.s_addr = INADDR_ANY;//*((LPIN_ADDR)*hostEntry->h_addr_list);
	esp_state.sock_info[sock].sin_port = htons(port);

//	if ( (connect(esp_state.socks[sock],(LPSOCKADDR)&esp_state.sock_info[sock],sizeof(struct sockaddr))) == ESP_SOCKET_ERROR){
//		esp_state.socks[sock] = ESP_INVALID_SOCKET;

//		if (GetLastError() == ESP_ECONNREFUSED){
		/*	if (esp_state.debug_level > 0)	cu_esp_debug("Remote actively refused connection, wrong port?",0); */
//			return ESP_INVALID_SOCKET;
//		}else{
		/*	if (esp_state.debug_level > 0)	cu_esp_debug("Failed to connect, timeout or socket error",0); */
//			return ESP_INVALID_SOCKET;
//			}
//		}

//		unsigned long block_mode = 1;
#ifdef _WIN32
//		if (ioctlsocket(esp_state.socks[sock],FIONBIO,&block_mode) != 0){
#else
//		if (ioctl(esp_state.socks[sock],FIONBIO,&block_mode) != 0){
#endif
	/*		if (esp_state.debug_level > 0)	cu_esp_debug("Ioctl() failed to set non-blocking mode, error",GetLastError()); */
//		return ESP_INVALID_SOCKET;
//	}

	sint8 optval = 1;
	int optlen = sizeof(sint8);
	setsockopt(esp_state.socks[sock],IPPROTO_TCP,TCP_NODELAY,(char *)&optval,optlen);

	return 0;
/*    return connect(socket,name,name_len); */
}


sint32 cu_esp_listen(uint32 port){

	/* if (esp_state.debug_level > 0)	cu_esp_debug("esp_Listen()\n",port); */
	return 0;

}


sint32 cu_esp_create_socket(uint32 s, uint32 proto, uint32 port){

	if (proto == ESP_PROTO_TCP)
		esp_state.socks[s] = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	else /* UDP */
		esp_state.socks[s] = socket(AF_INET, SOCK_DGRAM, 0);

	return esp_state.socks[s];
}


void cu_esp_close_socket(uint32 socket){
	/* if (esp_state.debug_level)	cu_esp_debug("cu_esp_close_socket():",socket); */

	if (socket != ESP_ALL_CONNECTIONS){

#ifdef _WIN32
	closesocket(esp_state.socks[socket]);
#else
//	close(esp_state.socks[socket]);
#endif
	esp_state.socks[socket] = ESP_INVALID_SOCKET;

	}else{ /* Close all connections */

		for (uint32 i=0;i<5;i++){
#ifdef _WIN32
			closesocket(esp_state.socks[i]);
#else
//			close(esp_state.socks[i]);
#endif
			esp_state.socks[i] = ESP_INVALID_SOCKET;

		}
	}
}

sint32 cu_esp_get_last_error(){
#ifdef _WIN32
	return WSAGetLastError();
#else
	return errno;
#endif
}


sint32 cu_esp_net_send(uint32 s, const char *buf, sint32 len, sint32 flags){
	return send(esp_state.socks[s],buf,len,flags);
}



sint32  cu_esp_net_recv(uint32 s, const char *buf, sint32 len, sint32 flags){
	return 0;
}


void cu_esp_reset_uart(){

	esp_state.avr_tx_buf_pos =
	esp_state.avr_rx_buf_pos =
	esp_state.avr_rx_buf_bytes = 
	esp_state.tx_buf_pos =
	esp_state.rx_buf_pos =
	esp_state.rx_buf_bytes = 0;
	
	for (uint32 i=0;i<sizeof(esp_state.avr_tx_buf);i++)
		esp_state.avr_tx_buf[i] = 0;
	for (uint32 i=0;i<sizeof(esp_state.avr_rx_buf);i++)
		esp_state.avr_rx_buf[i] = 0;
//	for (uint32 i=0;i<sizeof(esp_state.cmd_buf);i++)
//		cmd_buf[i] = 0;	
}


void cu_esp_set_boot_state(){

	cu_esp_close_socket(ESP_ALL_CONNECTIONS);
	esp_state.state = (esp_state.state & ESP_DID_FIRST_TICK)?ESP_DID_FIRST_TICK:0;
	
	esp_state.state |= (ESP_START_UP|ESP_AP_CONNECTED|ESP_AS_STA|ESP_AP_CONNECTED);
	esp_state.busy_cycles = 0;
	esp_state.uart_at_mode = ESP_MODE_TEXT;
	esp_state.ready = 1;
	cu_esp_reset_uart();
}




auint cu_esp_handle_reset(){

	if (esp_state.reset_pin && esp_state.reset_pin_prev) /* We are operating */
		return 0;

	if (!esp_state.reset_pin){ /* Can't operate when RST pin grounded */

		cu_esp_reset_uart();
		cu_esp_timed_stall(0);
		cu_esp_reset_uart(); /* We are not listening */
		esp_state.reset_pin_prev = 0;
		return 1;
	}else if (!esp_state.reset_pin_prev){ /* RST pin just got released, boot */

		esp_state.reset_pin_prev = 1;
		cu_esp_reset_uart();
		cu_esp_timed_stall(ESP_RESET_BOOT_DELAY);
		esp_state.wifi_timer = 1;
		esp_state.wifi_delay = ESP_AT_CWJAP_DELAY;
		cu_esp_reset_uart(); /* We are not listening, wont get to read any data during this process */
	}
	
	/* printf((const char*)"\nESP8266 Emulation Core %s Start Up\n",esp_CORE_VERSION); */
	/* esp_state.state &= ~ESP_START_UP; */
	cu_esp_load_config();
	cu_esp_reset_uart();
	if (!esp_state.reset_pin) /* Reset again before boot was complete, do not send startup messages */
		return 1;

	cu_esp_txp(start_up_string); /* Includes "ready\r\n" */
	cu_esp_txp_ok();

	if (cu_esp_init_sockets() == ESP_SOCKET_ERROR){

		esp_state.state &= ~ESP_INTERNET_ACCESS;
		/* cu_esp_debug("esp_cu_esp_init_sockets() FAILED",0); */
		return 1;
	}
		
	return 0; /* Ready to operate */
}




void cu_esp_timed_stall(uint32 cycles){
return;
	/* Allow UART and clock synchronization with Uzebox. If Uzebox thread detects module thread is not updating the UART it locks in case the thread is stalled. */
	/* esp_state.busy_cycles = cycles; */
	/* totalcycles += esp_state.module_clock; */
	/* printf("%d\n",totalcycles); */

/*
Observation: it appears uzebox thread is moving along much faster....
*/

	do{
		/* esp_state.module_clock++; hack */
		/* UART data synchronization(thread/race safe) */

		if (esp_state.tx_requested){	/* Uzebox has requested we sync our Tx, it will not read from this buffer until we clear the flag */
/* asm volatile("": : :"memory"); memory fence */
	
			/* To get this request, we already know Uzebox has exhausted all previous bytes */
			for (uint32 i=0;i<esp_state.tx_buf_pos;i++){
				/* esp_state.avr_rx_buf_bytes */
				esp_state.avr_rx_buf[i]= esp_state.tx_buf[i];
			}
			esp_state.avr_rx_buf_bytes = esp_state.tx_buf_pos;
			esp_state.tx_buf_pos = 0;

asm volatile("": : :"memory"); /* Memory fence */
			esp_state.tx_requested = 0; /* Let Uzebox know we are done and it can report new data, if any */
		}



		if (esp_state.avr_tx_buf_pos){ /* Uzebox has data ready */
 			if (!esp_state.avr_tx_requested) /* No request in progress? */
				esp_state.avr_tx_requested = 1; /* Tell Uzebox to send it's data */
			while (esp_state.avr_tx_requested){ /* Wait until it is done */
				esp_state.decoherence = 0;
			}
/*		else{  Request already in progress, Uzebox always resets this to indicate it is not stalled 
 TODO DO WE NEED THIS FOR TIMING?!?!?!?!?!?!?!?!?! 
				while (esp_state.avr_tx_requested){  Stall until Uzebox thread continues on 
					 Sleep(0); 
				}
			}
*/
		}

		/* UART synchronization end */

	/*	Sleep(0); try to yield to other thread, important for speed!? */

		/* A couple cycles here from race conditions should not matter much, no other issues with this?! */
		uint32 Time = esp_state.module_clock;
		uint32 Elapsed = Time-esp_state.old_module_clock;
		esp_state.old_module_clock = Time;

		if (cycles <= Elapsed)
			cycles = 0;
		else
			cycles -= Elapsed;

		asm volatile("": : :"memory"); /* Memory fence */
		esp_state.decoherence = 0; /* Let Uzebox thread know we are not hung up too long */

		if (esp_state.rx_await_time){

		/* if (esp_state.rx_await_time >= ESP_UNVARNISHED_DELAY) */
		/*	printf("d"); */
			esp_state.rx_await_time += Elapsed;
		}
		if (esp_state.server_timer){
			esp_state.server_timer += Elapsed;
			if (esp_state.server_timer > esp_state.server_timeout){ /* End of listening period */
				cu_esp_close_socket(5);
			}
				
		}

		if (esp_state.wifi_timer){
			esp_state.wifi_timer += Elapsed;
			if (esp_state.wifi_timer > esp_state.wifi_delay){
				esp_state.wifi_timer = 0; /* Turn off counter, do not spawn the message again */
				/* TODO MAKE IT CONNECT */
				cu_esp_txp((const char*)"WIFI GOT IP\r\n");
			}
		}

asm volatile("": : :"memory"); /* Memory fence */

	/* TODO KEEP 64 BIT TIMER AND NEVER RESET, SIMPLY COMPARE OLD AND NEW VALUE, 64 BIT WILL NOT ROLL OVER FOR THOUSANDS OF DAYS */
	/* esp_state.module_clock = 0; */
	/* RACE CONDITION ON SETTING 0 LOSES CYCLES? MANY MANY CYCLES?!?!?!?!?!?! */

	}while (cycles); /* Delay for the specified cycle count based off Uzebox clock */	
}


void cu_esp_txp_error(){
	cu_esp_txp((const char*)"ERROR\r\n");
}


void cu_esp_txp_ok(){
	cu_esp_txp((const char*)"OK\r\n");
}


auint cu_esp_host_serial_start(sint8 *dev, auint baud){


}


void cu_esp_host_serial_end(){
	
}

void cu_esp_host_serial_write(){


}

auint cu_esp_host_serial_read(){


}
