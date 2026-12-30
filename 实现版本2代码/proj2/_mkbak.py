import io

def rd(f):
    return open(f, 'rb').read().decode('utf-8')

def wr(f, s, crlf):
    b = s.encode('utf-8')
    open(f, 'wb').write(b)

# main.c: remove added startup line
s = rd('main.c')
old = '\tprintf("[阈值] 当前温度阈值: %.1f ~ %.1f C\\n", g_temp_min, g_temp_max);\n'
assert old in s, 'main.c pattern'
s2 = s.replace(old, '', 1)
wr('main.c.20261229-before-cleanoutput.bak', s2, False)

# gps_report.c: re-insert TX frame hex block (CRLF) before //数据上报
s = rd('gps_report.c')
old = '\t//数据上报\r\n'
assert s.count(old) == 1, 'gps_report.c pattern'
block = ('\t//车载定位数据\r\n'
         '\tprintf("TX frame (hex):\\n");\r\n'
         '\tfor(i=0; i<Net_Send_Datalen; i++) {\r\n'
         '\t\tprintf("%02X ", Net_SendBuf[i]);\r\n'
         '\t}\r\n'
         '\tprintf("\\n");\r\n'
         '\t\r\n'
         '\t//数据上报\r\n')
s2 = s.replace(old, block, 1)
wr('gps_report.c.20261229-before-cleanoutput.bak', s2, True)

# net_client.c: restore int n,i and recv hex print
s = rd('net_client.c')
old = '\tint n;\n'
assert s.count(old) == 1, 'net_client int n'
s = s.replace(old, '\tint n, i;\n', 1)
old2 = '\treturn n;\n}'
assert old2 in s, 'net_client return'
# restore recv print before return n (only in net_recv_dump)
old3 = '\tn = recv(g_sock, (char *)rbuf, sizeof(rbuf), 0);\n\tif (n <= 0)\n\t\treturn 0;\n\n\treturn n;\n'
assert old3 in s, 'net_client recv block'
s2 = s.replace(old3, '\tn = recv(g_sock, (char *)rbuf, sizeof(rbuf), 0);\n\tif (n <= 0)\n\t\treturn 0;\n\n\tprintf("[net] recv %d bytes: ", n);\n\tfor (i = 0; i < n; i++)\n\t\tprintf("%02X ", rbuf[i]);\n\tprintf("\\n");\n\treturn n;\n', 1)
wr('net_client.c.20261229-before-cleanoutput.bak', s2, False)
print('backups ok')
