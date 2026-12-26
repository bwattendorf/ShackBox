/* A strong ui_private() (ui/secret_kbd.c's), said by the test: the weak one
 * of remote/transfer.c gives way to it as in the app */
int host_private;
int ui_private(void)
{
    return host_private;
}
