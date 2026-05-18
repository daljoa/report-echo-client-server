# report-echo-client-server

TCP echo client/server assignment.

## Demo

[실행 영상 바로 보기](https://daljoa.github.io/report-echo-client-server/)

## Build

```bash
make
```

## Run

Server:

```bash
./echo-server 1234 -e -b
```

Client:

```bash
./echo-client 127.0.0.1 1234
```

## Files

- `echo-client.cpp`
- `echo-server.cpp`
- `Makefile`
- `demo.mp4`
