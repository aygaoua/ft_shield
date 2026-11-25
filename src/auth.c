#include "ft_shield.h"

int authenticate_client(client_t *client, const char *input)
{
    switch (client->state) {
        case STATE_WAIT_FIRST_PASS:
            if (verify_password(input, PASSWORD_STEP1_HASH)) {
                client->state = STATE_WAIT_SECOND_PASS;
                send_response(client->fd, PROMPT_KEYCODE);
                return (1);
            }
            send_response(client->fd, MSG_AUTH_FAILED);
            send_response(client->fd, PROMPT_KEYCODE);
            return (0);

        case STATE_WAIT_SECOND_PASS:
            if (verify_password(input, PASSWORD_STEP2_HASH)) {
                client->state = STATE_AUTHENTICATED;
                return (1);
            }
            client->state = STATE_WAIT_FIRST_PASS;
            send_response(client->fd, MSG_AUTH_FAILED);
            send_response(client->fd, PROMPT_KEYCODE);
            return (0);

        default:
            return (1);
    }
}

char *hash_password(const char *password)
{
    static char hash[128];
    char *salt = "$6$FT_SHIELD_SALT$";
    char *result = crypt(password, salt);
    if (result) {
        strncpy(hash, result, sizeof(hash) - 1);
        hash[sizeof(hash) - 1] = '\0';
        return (hash);
    }
    return (NULL);
}

int verify_password(const char *password, const char *hash)
{
    char *result = crypt(password, hash);
    if (result && strcmp(result, hash) == 0) {
        return (1);
    }
    return (0);
}