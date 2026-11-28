NAME = ft_shield

CC = gcc
CFLAGS = -Wall -Wextra -Werror -std=c99 -Iinclude
LDFLAGS = -lcrypt

SRC_DIR = src
OBJ_DIR = obj

SRCS = $(SRC_DIR)/main.c \
       $(SRC_DIR)/daemon.c \
       $(SRC_DIR)/network.c \
       $(SRC_DIR)/auth.c \
       $(SRC_DIR)/shell.c \
       $(SRC_DIR)/persistence.c \
       $(SRC_DIR)/utils.c

OBJS = $(SRCS:$(SRC_DIR)/%.c=$(OBJ_DIR)/%.o)

all: $(NAME)

$(NAME): $(OBJS)
	$(CC) $(CFLAGS) -o $(NAME) $(OBJS) $(LDFLAGS)

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(OBJ_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -rf $(OBJ_DIR)

fclean: clean
	rm -f $(NAME)

re: fclean all

install: $(NAME)
	@echo "Installing ft_shield (requires root)..."
	@cp $(NAME) /bin/ft_shield
	@chmod 755 /bin/ft_shield
	@cp init.d/ft_shield /etc/init.d/ft_shield
	@chmod 755 /etc/init.d/ft_shield
	@echo "Enabling service for auto-start on boot..."
	@if command -v systemctl >/dev/null 2>&1; then \
		systemctl enable ft_shield; \
	elif command -v update-rc.d >/dev/null 2>&1; then \
		update-rc.d ft_shield defaults; \
	else \
		echo "Warning: Could not enable service automatically. Enable manually."; \
	fi
	@echo "Installation complete. Run 'ft_shield' as root to activate."

uninstall:
	@echo "Uninstalling ft_shield (requires root)..."
	@service ft_shield stop 2>/dev/null || systemctl stop ft_shield 2>/dev/null || true
	@update-rc.d -f ft_shield remove 2>/dev/null || systemctl disable ft_shield 2>/dev/null || true
	@rm -f /etc/init.d/ft_shield
	@rm -f /bin/ft_shield
	@rm -f /var/run/ft_shield.pid
	@rm -f /var/lock/ft_shield.lock
	@echo "Uninstallation complete."

.PHONY: all clean fclean re install uninstall