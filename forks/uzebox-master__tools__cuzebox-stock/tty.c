#include <sys/ioctl.h>
#include <termios.h>
#include "types.h"

char serial_name[64];//system name
int serial_port;//handle

static auint tty_config();
static auint tty_init(sint8 *serial_name){//initialize a real physical serial device on the user's machine to the emulated Uzebox

	if(serial_name == NULL)
		serial_name = "/dev/ttyUSB0";


	struct termios port_settings;
	memset(&port_settings, 0, sizeof(port_settings));
	port_settings.c_cflag = CS8 | 0 | 0 | CLOCAL | CREAD;//8|N|1|...
	port_settings.c_iflag = IGNPAR;
	port_settings.c_oflag = 0;
	port_settings.c_lflag = 0;
	port_settings.c_cc[VMIN] = 0;      /* block untill n bytes are received */
	port_settings.c_cc[VTIME] = 0;     /* block untill a timer expires (n * 100 mSec.) */	
	cfsetispeed(&port_settings, B115200);

	serial_port = open(serial_name, O_RDWR | O_NOCTTY | O_NDELAY);

	if(serial_port == -1){
		print_message("\e[31;3m**ERROR**: cannot open serial port %s\e[0m", serial_name);
		return -1;
	}

HANDLE open_serial_port(const char * device){
//printf("opening [%s]\n", device);
	HANDLE port = CreateFileA(device, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (port == INVALID_HANDLE_VALUE){
//		print_error(device);
		return INVALID_HANDLE_VALUE;
	}

	// Flush away any bytes previously read or written.
	BOOL success = FlushFileBuffers(port);
	if (!success){
		print_error("Failed to flush serial port");
		CloseHandle(port);
		return INVALID_HANDLE_VALUE;
	}

	// Configure read and write operations to time out after 100 ms.
	COMMTIMEOUTS timeouts = {0};
	timeouts.ReadIntervalTimeout = 0;
	timeouts.ReadTotalTimeoutConstant = 100;
	timeouts.ReadTotalTimeoutMultiplier = 0;
	timeouts.WriteTotalTimeoutConstant = 100;
	timeouts.WriteTotalTimeoutMultiplier = 0;

	success = SetCommTimeouts(port, &timeouts);
	if (!success){
		print_error("Failed to set serial timeouts");
		CloseHandle(port);
		return INVALID_HANDLE_VALUE;
	}

	// Set the baud rate and other options.
	DCB state = {0};
	state.DCBlength = sizeof(DCB);
	state.BaudRate = BAUD_RATE;
	state.ByteSize = 8;
	state.Parity = NOPARITY;
	state.StopBits = ONESTOPBIT;
	success = SetCommState(port, &state);
	if (!success){
		print_error("Failed to set serial settings");
		CloseHandle(port);
		return INVALID_HANDLE_VALUE;
	}

	return port;
}
}

static auint tty_config(int bits, int stop_bit, int parity, int parity){

	struct termios port_settings;
	memset(&port_settings, 0, sizeof(port_settings));
	port_settings.c_cflag = CS8 | 0 | 0 | CLOCAL | CREAD;//8|N|1|...
	port_settings.c_iflag = IGNPAR;
	port_settings.c_oflag = 0;
	port_settings.c_lflag = 0;
	port_settings.c_cc[VMIN] = 0;      /* block untill n bytes are received */
	port_settings.c_cc[VTIME] = 0;     /* block untill a timer expires (n * 100 mSec.) */	
	cfsetispeed(&port_settings, B115200);
}
