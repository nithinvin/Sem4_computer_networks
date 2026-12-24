# How TCP sockets work

This document explains TCP sockets using the chat program in this folder ([server.c](server.c) and [client.c](client.c)). It starts with concrete bytes and addresses, then climbs one level at a time to the abstract picture.

| Level | Question it answers |
|---|---|
| [0. Foundations](#level-0-foundations) | What are addresses, ports, packets and file descriptors? |
| [1. The socket calls](#level-1-the-socket-calls) | What does each function in our program do? |
| [2. TCP on the wire](#level-2-tcp-on-the-wire) | What do the two machines send each other? |
| [3. Inside the kernel](#level-3-inside-the-kernel) | Where does data wait, and why do calls block? |
| [4. Reliability and speed](#level-4-reliability-and-speed) | How does TCP cope with loss, slow readers and busy networks? |
| [5. The abstract picture](#level-5-the-abstract-picture) | What is a TCP connection, in general? |

**Where the data comes from.** Values marked *captured* were recorded while running this chat program on Linux 6.18 (WSL2), with both programs on one machine. Examples marked *illustrative* use made-up values.

---

## Level 0: Foundations

**What this level adds:** the raw materials. **Question:** what do two programs need before they can exchange even one byte?

### Messages are bytes

When you type `hi server` and press Enter, the program does not send "a message". It sends 10 bytes:

```
 h  i     s  e  r  v  e  r  \n
68 69 20 73 65 72 76 65 72 0a
```

The Enter key is the last byte, `0a`. The server's greeting, `Hello from the server!\n`, is 23 bytes. These two numbers, 10 and 23, come back at Level 2.

### An IP address finds the machine

An IPv4 address is a 32-bit number, written as four bytes from 0 to 255.

| Address | Meaning |
|---|---|
| `127.0.0.1` | Loopback: "this same machine". The packets never leave the computer |
| `192.168.1.20` | A typical private address on a home or college network (*illustrative*) |
| `0.0.0.0` | When binding: "every IPv4 address this machine has" |

### A port finds the program

One machine runs many network programs, so an address is not enough. A port is a 16-bit number (0 to 65535) that identifies which one you want.

In one *captured* run:

- The server used port **8080**, because our code asked for it.
- The client used port **43872**, because Linux picked it. Such temporary ports are called *ephemeral ports*, and this machine takes them from 32768 to 60999.

```mermaid
flowchart LR
    subgraph M["One machine: 127.0.0.1"]
        C["client program<br/>port 43872"]
        S["server program<br/>port 8080"]
    end
    C -->|"to 127.0.0.1:8080"| S
    S -->|"to 127.0.0.1:43872"| C
```

An address plus a port, such as `127.0.0.1:8080`, is called an *endpoint*.

### Byte order: why `htons` exists

Port 8080 is `0x1F90` in hexadecimal, which is two bytes: `1F` and `90`. Computers disagree on which to store first.

| Order | Bytes in memory | Used by |
|---|---|---|
| Big-endian | `1F 90` | Network protocols |
| Little-endian | `90 1F` | x86 processors, including most PCs |

If an x86 program skipped the conversion, the network would read `90 1F`, which is port **36895**. The server would listen on the wrong port with no error. `htons()` ("host to network short") prevents this: [server.c line 63](server.c#L63).

### Data travels in packets, and packets are unreliable

The network carries separate chunks called *packets*. Each layer wraps the one above in its own header:

```mermaid
flowchart TB
    subgraph E["Ethernet or Wi-Fi frame: next hop on the local network"]
        subgraph I["IP packet: from which machine, to which machine"]
            subgraph T["TCP segment: ports, sequence numbers, flags"]
                D["Your data: hi server, 10 bytes"]
            end
        end
    end
```

IP only makes a best effort. A packet may be lost, duplicated, or arrive out of order. **TCP exists to hide those problems.**

### A file descriptor is a program's handle

On Linux, a program refers to open files, terminals and sockets by small integers called *file descriptors*. *Captured* from the running server:

```
0 -> input
1 -> output
2 -> errors
3 -> socket:[17188]     the listening socket
4 -> socket:[17189]     the connection to the client
```

The server has **two** sockets. Level 1 explains why.

> **Recap.** Messages are bytes. An IP address finds a machine, and a port finds a program on it. Packets carry the bytes but may go missing. A program holds a socket through a small integer.

---

## Level 1: The socket calls

**What this level adds:** the functions that turn those raw materials into a conversation. **Question:** what does each line of our program ask the operating system to do?

### A phone call comparison

| Phone | Server call | Client call |
|---|---|---|
| Get a phone | `socket()` | `socket()` |
| Get a known number | `bind()` | |
| Switch the ringer on | `listen()` | |
| Dial | | `connect()` |
| Pick up | `accept()` | |
| Talk | `send()` / `recv()` | `send()` / `recv()` |
| Hang up | `close()` | `close()` |

The comparison breaks in one place: after picking up, the server gets a *new* phone for that caller, and the original can keep ringing.

### The whole conversation

```mermaid
sequenceDiagram
    participant S as Server program
    participant C as Client program
    S->>S: socket() returns fd 3
    S->>S: bind() to 0.0.0.0 port 8080
    S->>S: listen()
    S->>S: accept() blocks and waits
    C->>C: socket() returns fd 3
    C->>S: connect() to 127.0.0.1 port 8080
    S->>S: accept() returns fd 4
    S->>C: send() Hello from the server!
    C->>S: send() hi server
    S->>C: send() hi client
    C->>S: close()
    S->>S: recv() returns 0
    S->>S: close()
```

Both programs have an fd 3. That is not a conflict, because each process has its own numbering.

### Each call in turn

**`socket(AF_INET, SOCK_STREAM, 0)`** ([server.c line 52](server.c#L52)) creates a socket. `AF_INET` means IPv4, and `SOCK_STREAM` means a reliable byte stream, which is TCP. Nothing is sent yet.

**`bind()`** ([line 64](server.c#L64)) attaches the socket to `0.0.0.0:8080`. Clients must know the port in advance, so the server fixes it.

**`listen()`** ([line 69](server.c#L69)) makes the socket *passive*: it will receive connections rather than start one. *Captured* immediately afterwards:

```
State  Local Address:Port  Peer Address:Port
LISTEN 0.0.0.0:8080        0.0.0.0:*
```

The peer is `*` because nobody is connected.

**`connect()`** ([client.c line 63](client.c#L63)) contacts the server. The client did not call `bind()`, so Linux chose its port. If nothing is listening, you get this (*captured*):

```
connect: Connection refused
```

**`accept()`** ([server.c line 75](server.c#L75)) waits for a client, then returns a **new** socket. *Captured* once the client had connected:

```
State  Local Address:Port  Peer Address:Port
LISTEN 0.0.0.0:8080        0.0.0.0:*            server fd 3
ESTAB  127.0.0.1:8080      127.0.0.1:43872      server fd 4
ESTAB  127.0.0.1:43872     127.0.0.1:8080       client fd 3
```

The last two rows are the two ends of **one** connection, with the addresses swapped.

```mermaid
flowchart LR
    C["client fd 3<br/>127.0.0.1:43872"]
    subgraph Server
        L["fd 3: listening socket<br/>only accepts new clients"]
        A["fd 4: connected socket<br/>carries the chat"]
    end
    C -.->|"connect()"| L
    L -.->|"accept() creates"| A
    C <-->|"send() and recv()"| A
```

**`send()` and `recv()`** move bytes. What `recv()` returns matters:

| Return value | Meaning |
|---|---|
| Greater than 0 | That many bytes arrived |
| 0 | The other side has finished sending |
| -1 | An error, explained by `errno` |

**`close()`** releases the socket. When the client typed `exit`, the server's `recv()` returned 0 and it printed `Client disconnected.` ([line 31](server.c#L31)).

### Can a client call `bind()`, `listen()` and `accept()`?

A client *may* call `bind()` to choose its own port, but it rarely needs to. `listen()` and `accept()` are for the side that waits. The side that starts the connection uses `connect()`.

> **Recap.** The server calls `socket`, `bind`, `listen`, `accept`. The client calls `socket`, `connect`. `accept()` returns a separate socket per client. A `recv()` of 0 means the other side has finished.

---

## Level 2: TCP on the wire

**What this level adds:** the segments that those calls cause. **Question:** what do the two machines send each other?

### The TCP header

Each segment begins with a header of at least 20 bytes. The important fields are:

| Field | Purpose |
|---|---|
| Source and destination port | Which programs, for example 43872 to 8080 |
| Sequence number | Position of this segment's first byte in the stream |
| Acknowledgement number | The next byte I expect from you |
| Flags | `SYN` starts, `ACK` acknowledges, `FIN` finishes, `RST` aborts |
| Window | How many more bytes I have room for |
| Checksum | Detects damaged data |

### Our chat, segment by segment

Below is the chat as segments. Sequence numbers are relative, starting at 0. Real ones start at an unpredictable value.

```mermaid
sequenceDiagram
    participant C as Client 43872
    participant S as Server 8080
    Note over C,S: Handshake
    C->>S: 1. SYN seq=0
    S->>C: 2. SYN+ACK seq=0 ack=1
    C->>S: 3. ACK ack=1
    Note over C,S: Data
    S->>C: 4. seq=1, 23 bytes: Hello from the server!
    C->>S: 5. ACK ack=24
    C->>S: 6. seq=1, 10 bytes: hi server
    S->>C: 7. ACK ack=11
    S->>C: 8. seq=24, 10 bytes: hi client
    C->>S: 9. ACK ack=34
    Note over C,S: Close
    C->>S: 10. FIN seq=11
    S->>C: 11. ACK ack=12
    S->>C: 12. FIN seq=34
    C->>S: 13. ACK ack=35
```

This sequence is worked out from TCP's rules, not from a packet capture, but Linux's own counters agree with it. *Captured* from the client's socket just before closing:

| Counter | Value | Matches |
|---|---|---|
| `segs_out` | 5 | Segments 1, 3, 5, 6, 9 |
| `segs_in` | 4 | Segments 2, 4, 7, 8 |
| `bytes_sent` | 10 | `hi server\n` |
| `bytes_received` | 33 | 23 + 10 |

### Reading the sequence numbers

**Every byte is numbered.** The greeting is 23 bytes starting at 1, so it fills positions 1 to 23. The client replies `ack=24`: "I have everything before 24." The server's next message therefore starts at 24, fills 24 to 33, and is answered with `ack=34`.

**Each direction counts separately.** Two independent streams share one connection, which is why both people can type at once.

**`SYN` and `FIN` each use one number**, so they can be acknowledged like data. That is why the first data byte is number 1.

### Why three handshake steps?

Each side must announce its starting number and learn that the other received it.

| Step | What becomes known |
|---|---|
| `SYN` | The server learns the client's starting number |
| `SYN+ACK` | The client learns the server's number, and that its own arrived |
| `ACK` | The server learns that its own arrived |

Two steps would leave the server unsure whether the client heard it.

### Closing, and `TIME-WAIT`

Each direction is closed separately with its own `FIN`. Segments 11 and 12 are often combined into one, so closing takes three or four segments.

After the client exited, this remained (*captured*):

```
TIME-WAIT  127.0.0.1:43872  127.0.0.1:8080
```

Both programs had finished with the connection, but Linux remembers it for 60 seconds on the side that **closed first**. This allows the final `ACK` to be sent again if it was lost, and stops late packets being mistaken for part of a new connection.

If the *server* exits first, `TIME-WAIT` sits on port 8080, and restarting could fail with `Address already in use`. That is why the server sets `SO_REUSEADDR` ([line 57](server.c#L57)).

### Connection states

```mermaid
stateDiagram-v2
    [*] --> CLOSED
    CLOSED --> LISTEN: server calls listen()
    CLOSED --> SYN_SENT: client calls connect(), sends SYN
    LISTEN --> SYN_RECEIVED: receives SYN, sends SYN+ACK
    SYN_SENT --> ESTABLISHED: receives SYN+ACK, sends ACK
    SYN_RECEIVED --> ESTABLISHED: receives ACK
    ESTABLISHED --> FIN_WAIT_1: closes first, sends FIN
    FIN_WAIT_1 --> FIN_WAIT_2: receives ACK
    FIN_WAIT_2 --> TIME_WAIT: receives FIN, sends ACK
    TIME_WAIT --> CLOSED: after a delay
    ESTABLISHED --> CLOSE_WAIT: receives FIN, sends ACK
    CLOSE_WAIT --> LAST_ACK: program calls close(), sends FIN
    LAST_ACK --> CLOSED: receives ACK
```

In our run, the client took the `FIN_WAIT` path and the server took the `CLOSE_WAIT` path. The diagram leaves out rare cases, such as both sides closing at once.

> **Recap.** Three segments open a connection and agree on starting numbers. Every byte is numbered and acknowledged, separately in each direction. Each side closes its own direction, and the first to close waits in `TIME-WAIT`.

---

## Level 3: Inside the kernel

**What this level adds:** the operating system between your program and the wire. **Question:** where does data wait, and why do calls sometimes stop and wait too?

### Every connection has two buffers at each end

`send()` does not put bytes on the network. It copies them into a *send buffer* in the kernel, and usually returns at once. The kernel transmits them. At the far end, they wait in a *receive buffer* until the program calls `recv()`.

```mermaid
flowchart LR
    subgraph A["Client machine"]
        A1["client program"] -->|"send() copies"| A2["send buffer"]
    end
    subgraph B["Server machine"]
        B2["receive buffer"] -->|"recv() copies"| B1["server program"]
    end
    A2 -->|"TCP segments"| B2
    B2 -.->|"ACKs"| A2
```

So a successful `send()` means **"the kernel has it"**, not "the other person has read it". The kernel keeps a copy until it is acknowledged, in case it must be sent again.

### Watching data wait

Our server chats with one client at a time. While it was busy, a *second* client connected and typed `anyone there`. *Captured* (on port 8099 for this test):

```
State  Recv-Q  Local Address:Port  Peer Address:Port
LISTEN 1       0.0.0.0:8099        0.0.0.0:*
ESTAB  0       127.0.0.1:8099      127.0.0.1:57238     first client
ESTAB  13      127.0.0.1:8099      127.0.0.1:57252     second client
```

- The second client printed `Connected`, although the server **never called `accept()` for it**. The kernel completes handshakes by itself.
- `Recv-Q 13` is `anyone there\n`: 13 bytes waiting for a program to read them.
- `LISTEN 1` means one finished connection is waiting to be accepted.

```mermaid
flowchart LR
    N["SYN arrives"] --> H["handshake in progress"]
    H -->|"final ACK arrives"| Q["accept queue"]
    Q -->|"accept()"| F["new fd for the program"]
```

The `1` in `listen(server_fd, 1)` is the *backlog*, which limits how many connections may wait in the accept queue.

### TCP is a stream: it does not keep messages apart

This is the most common surprise in socket programming. In a *captured* test, one side called `send()` three times, and the other called `recv()` once:

```
send("one\n")  send("two\n")  send("three\n")
recv() returned "one\ntwo\nthree\n"
```

Three sends became one receive. The opposite happens too. After sending 2000 bytes, a program reading up to 1023 at a time, as ours does, received:

```
recv() returned 1023 bytes
recv() returned 977 bytes
```

```mermaid
flowchart LR
    subgraph Sends
        S1["one"]
        S2["two"]
        S3["three"]
    end
    S1 --> P["a single run of bytes<br/>one, two, three"]
    S2 --> P
    S3 --> P
    P --> R["recv() returns whatever<br/>is there, up to the buffer size"]
```

TCP guarantees the **bytes and their order**, not the boundaries. Real protocols mark the boundaries themselves:

| Method | Example |
|---|---|
| Delimiter | End each message with `\n` |
| Length first | Send `10`, then 10 bytes |
| Fixed size | Every message is exactly 64 bytes |

Our chat prints whatever arrives, so messages sent very quickly may share one `Client:` label. People type slowly enough that this rarely shows.

### Blocking, and why the chat uses `poll()`

By default, `recv()` *blocks*: if the receive buffer is empty, the kernel puts the program to sleep until something arrives. `accept()` does the same when there is no client.

A chat must wait for the keyboard **and** the network. A program asleep in `recv()` cannot notice your typing. `poll()` ([server.c line 26](server.c#L26)) solves this by sleeping until *either* is ready:

```mermaid
flowchart TD
    P["poll(): sleep until something is ready"] --> Q{"What is ready?"}
    Q -->|"socket"| R["recv()"]
    R --> Z{"Returned 0?"}
    Z -->|"no"| PR["print the message"]
    Z -->|"yes"| X["stop chatting"]
    Q -->|"keyboard"| K["read() the line"]
    K --> E{"Typed exit?"}
    E -->|"no"| SE["send()"]
    E -->|"yes"| X
    PR --> P
    SE --> P
```

`send()` can block as well, when the send buffer is full. Level 4 shows how that happens.

> **Recap.** The kernel holds a send buffer and a receive buffer for each connection. It completes handshakes and stores data without the program's help. TCP carries a stream of bytes, not messages. Calls block when there is nothing to do, and `poll()` waits on several things at once.

---

## Level 4: Reliability and speed

**What this level adds:** what TCP does when conditions are bad. **Question:** how does an unreliable network become a reliable connection that is also fast?

### Lost packets are sent again

Suppose `hi server` is lost on the way (*illustrative*):

```mermaid
sequenceDiagram
    participant C as Client
    participant S as Server
    C-xS: seq=1, 10 bytes, lost
    Note over C: No ACK arrives, the timer expires
    C->>S: seq=1, 10 bytes, sent again
    S->>C: ACK ack=11
```

The sender starts a timer, called the *retransmission timeout* (RTO), and derives it from the measured round-trip time. *Captured* from our connection: a round trip of about 0.19 ms and an RTO of 204 ms. Linux keeps the RTO at roughly 200 ms or more, so small delays do not cause needless resends. Each further timeout doubles the wait.

The timer is the slow route. When later data arrives but an earlier piece is missing, the receiver repeats its last `ACK`:

```mermaid
sequenceDiagram
    participant A as Sender
    participant B as Receiver
    A->>B: bytes 1 to 100
    B->>A: ack=101
    A-xB: bytes 101 to 200, lost
    A->>B: bytes 201 to 300
    B->>A: ack=101 again
    A->>B: bytes 301 to 400
    B->>A: ack=101 again
    A->>B: bytes 401 to 500
    B->>A: ack=101 again
    Note over A: Three duplicates, so resend now
    A->>B: bytes 101 to 200
    B->>A: ack=501
```

This is *fast retransmit*. Notice the final `ack=501`: the receiver had kept the later bytes and needed only the gap. Sequence numbers also handle the other faults: duplicates are recognised and dropped, and out-of-order data is put back in order.

### Flow control: do not overwhelm the receiver

Each side advertises a *window*: the free space in its own receive buffer. The other side may not have more unacknowledged data in flight than that. *Captured* from our chat: `snd_wnd:65536`, so up to 65,536 bytes.

If a program stops calling `recv()` (*illustrative*, with a 3000-byte buffer):

| Step | Free space advertised | Sender may send |
|---|---|---|
| Start | 3000 | 3000 bytes |
| 2000 bytes arrive, not read | 1000 | 1000 bytes |
| 1000 more arrive | 0 | Nothing, it must wait |
| Program reads 3000 bytes | 3000 | 3000 bytes |

While the window is zero, the sender's own buffer fills up, and then its `send()` blocks. A slow reader slows the writer down automatically, which is called *backpressure*.

### Congestion control: do not overwhelm the network

The receiver may have room while a router in between does not. No one reports this directly, so the sender estimates it with a second limit, the *congestion window* (`cwnd`), mostly by watching for loss.

*Captured* from our connection: `cubic` (the algorithm) and `cwnd:10` (10 segments, Linux's usual starting value).

```mermaid
flowchart LR
    A["Start: cwnd 10"] --> B["Slow start<br/>10, 20, 40, 80<br/>doubles each round trip"]
    B -->|"threshold reached"| C["Congestion avoidance<br/>grows carefully"]
    B -->|"loss detected"| D["Reduce cwnd"]
    C -->|"loss detected"| D
    D --> C
    C -->|"timeout"| E["Drop to a tiny cwnd"]
    E --> B
```

The amount in flight is limited by whichever window is smaller:

```
data in flight <= min(receiver's window, congestion window)
```

### Why distance limits speed

A sender can have about one window in flight per round trip:

```
speed is about window / round-trip time
```

*Illustrative*, for 10 segments of 1460 bytes (14,600 bytes):

| Round trip | Approximate speed |
|---|---|
| 1 ms, local network | 14.6 MB/s |
| 50 ms, distant server | 292 KB/s |
| 200 ms, another continent | 73 KB/s |

The same window is 200 times slower at 200 ms than at 1 ms. This is why `cwnd` grows, and why new connections begin slowly.

The 1460 comes from the usual Ethernet limit of 1500 bytes per packet, minus 20 for the IP header and 20 for the TCP header. It is called the *maximum segment size* (MSS), and TCP options such as timestamps reduce it slightly. Loopback has no such cable limit, and our connection used 32,768.

### What if the other side vanishes?

| What happens | What our program sees |
|---|---|
| The peer types `exit` | `recv()` returns 0 |
| The peer's program crashes | Usually the same, because the kernel closes its sockets. It may be an error if unread data was discarded |
| The peer's network cable is unplugged | **Nothing**, until we try to send |

In the last case no `FIN` can arrive, and an idle connection sends nothing, so silence looks normal. Programs handle this with timeouts, with their own "are you there?" messages, or with TCP *keepalive*.

> **Recap.** Acknowledgements and timers repair loss. The receiver's window protects the receiver, and the congestion window protects the network. Speed is roughly window divided by round-trip time. A silent failure is only noticed by sending or by a timeout.

---

## Level 5: The abstract picture

**What this level adds:** the general rules behind all the details. **Question:** what *is* a TCP connection?

### A connection is shared state, not a wire

Nothing in the network joins the two programs. Routers forward each packet, and most know nothing of the connection. It exists because **two kernels hold matching records**: sequence numbers, windows, buffers and a state.

```mermaid
flowchart LR
    subgraph A["Kernel A"]
        A1["state: ESTABLISHED<br/>next to send: 11<br/>next expected: 34"]
    end
    subgraph B["Kernel B"]
        B1["state: ESTABLISHED<br/>next to send: 34<br/>next expected: 11"]
    end
    A1 <-->|"independent packets<br/>keep the records in step"| B1
```

Those are the relative numbers from segment 9 of Level 2: each side's "next to send" is the other's "next expected".

### A connection is named by four values

```
(source IP, source port, destination IP, destination port)
```

So thousands of clients can share server port 8080. In the two-client test:

| Client | Server | Connection |
|---|---|---|
| `127.0.0.1:57238` | `127.0.0.1:8099` | First |
| `127.0.0.1:57252` | `127.0.0.1:8099` | Second: only the client port differs |

A listening socket has no peer. It works like a factory that produces connected sockets.

### The contract

| TCP promises | TCP does not promise |
|---|---|
| Bytes arrive in order, without gaps or duplicates | Message boundaries |
| Lost data is resent, or you eventually get an error | Any particular delivery time |
| Both directions work at once | That the other *program* processed the data |
| The sender adapts to the receiver and network | Secrecy or proof of identity: that is the job of TLS |

Our chat is therefore **unencrypted**. Someone able to capture the traffic between the two machines could read it.

### Layers: each hides the problems of the one below

```mermaid
flowchart TB
    APP["Chat program<br/>meaning: messages between people"]
    SOCK["Socket API<br/>read and write a stream"]
    TCP["TCP<br/>reliable ordered bytes between programs"]
    IP["IP<br/>best-effort packets between machines"]
    LINK["Ethernet or Wi-Fi<br/>frames across one link"]
    APP --> SOCK --> TCP --> IP --> LINK
```

HTTP can replace the chat program, or Wi-Fi can replace Ethernet, and the other layers need not change. Swapping TCP itself is a bigger choice:

| | TCP (`SOCK_STREAM`) | UDP (`SOCK_DGRAM`) |
|---|---|---|
| Connection | Yes | No |
| Unit | Byte stream | Separate messages |
| Lost data | Resent | Your problem |
| Suits | Web, files, chat | Live calls, games, DNS |

### One pattern, many servers

Every TCP server is "accept, then serve". They differ in how they serve many clients at once:

```mermaid
flowchart TD
    L["listening socket"] --> A["accept()"]
    A --> O["One at a time<br/>our chat server"]
    A --> T["A thread or process per client<br/>simple, but costs memory"]
    A --> V["An event loop over many sockets<br/>poll() or epoll, scales well"]
```

Our program already has an event loop, watching two descriptors. A group chat would add the listening socket and every client to the same `poll()` list.

> **Recap.** A connection is matching state in two kernels, named by four values. It promises ordered bytes, not messages, timing or secrecy. Every layer hides the problems of the layer below.

---

## The whole ladder

```mermaid
flowchart BT
    L0["Level 0: bytes, addresses, ports, packets"]
    L1["Level 1: socket calls"]
    L2["Level 2: segments and sequence numbers"]
    L3["Level 3: kernel buffers and queues"]
    L4["Level 4: retransmission, flow and congestion control"]
    L5["Level 5: a reliable stream between two endpoints"]
    L0 -->|"calls put them to use"| L1
    L1 -->|"calls cause segments"| L2
    L2 -->|"segments fill buffers"| L3
    L3 -->|"buffers need managing"| L4
    L4 -->|"the details disappear"| L5
```

Follow the single message `hi server` up the ladder:

| Level | What `hi server` is |
|---|---|
| 0 | 10 bytes: `68 69 20 73 65 72 76 65 72 0a` |
| 1 | One `send()` on the client and one `recv()` on the server |
| 2 | A segment with `seq=1`, answered by `ack=11` |
| 3 | A copy in the send buffer, then 10 bytes in the server's receive buffer |
| 4 | Data that would be resent if lost, and counted against both windows |
| 5 | Part of a reliable, ordered stream between two programs |

## Try it yourself

1. **See the states.** Run the server and client, then in a third terminal run `ss -tan 'sport = :8080 or dport = :8080'`. Close the client and run it again to see `TIME-WAIT`.
2. **See a refused connection.** Run `./client` with no server running.
3. **See data waiting.** Connect a second client, type a line, and look at `Recv-Q`.
4. **See the segments.** Run `sudo tcpdump -i lo -nn port 8080` (you may need to install it) and compare its output with Level 2.
5. **Break something.** Remove `htons` in the server, recompile, and use `ss -tln` to find the port it really used.

## Glossary

| Term | Meaning |
|---|---|
| ACK | Acknowledgement: the number of the next byte expected |
| Accept queue | Finished connections waiting for `accept()` |
| Backlog | The limit on the accept queue, set by `listen()` |
| Backpressure | A slow reader causing the sender to slow down |
| Blocking | A call that sleeps until it can proceed |
| Congestion window (`cwnd`) | The sender's estimate of what the network can carry |
| Endpoint | An IP address plus a port |
| Ephemeral port | A temporary port chosen by the operating system |
| File descriptor | A small integer naming an open file or socket |
| FIN | Flag meaning "I have finished sending" |
| Loopback | `127.0.0.1`, the machine talking to itself |
| MSS | Maximum segment size: the most data in one segment |
| Network byte order | Big-endian, used in protocol headers |
| RST | Flag that aborts a connection |
| RTO | Retransmission timeout: the wait before resending |
| RTT | Round-trip time |
| Segment | One TCP header plus its data |
| Sequence number | A byte's position in the stream |
| Socket | The operating system's object for one end of communication |
| SYN | Flag that starts a connection |
| `TIME-WAIT` | The state kept briefly by the side that closed first |
| Window | Free receive space, as advertised to the sender |

## Going deeper

- **Manual pages:** `man 7 tcp`, `man 7 ip`, `man 2 listen`, `man 2 accept`, `man 2 poll`
- **Beej's Guide to Network Programming:** a friendly, free guide to sockets in C, at https://beej.us/guide/bgnet/
- **RFC 9293:** the current TCP specification, at https://www.rfc-editor.org/rfc/rfc9293
- **RFC 5681** (congestion control) and **RFC 9438** (CUBIC)
- **Books:** *TCP/IP Illustrated, Volume 1* by Fall and Stevens, and *UNIX Network Programming, Volume 1* by Stevens, Fenner and Rudoff
