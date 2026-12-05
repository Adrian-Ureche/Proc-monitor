# proc-monitor

A C++ HTTP daemon that reads process information from `/proc` and exposes endpoints to list processes (with optional filtering) and inspect individual processes by PID.

## Before You Build (Prerequisites & Installation)

### Required Tools & Packages

* **Docker Engine & Docker CLI:** Required to build the image and run the container.
* **Git (optional):** Useful for cloning or managing the repository.
* **`curl` (optional):** Helpful for sending HTTP requests and checking headers/status codes from the terminal.

### Installing on Ubuntu / Debian (Including Ubuntu 24.04 on WSL 2)

1. Update package lists and install required tools:

   ```bash
   sudo apt update
   sudo apt install -y ca-certificates curl gnupg git
   ```

2. Install Docker Engine and the Docker CLI (if not already installed):

   ```bash
   sudo install -m 0755 -d /etc/apt/keyrings
   sudo curl -fsSL https://download.docker.com/linux/ubuntu/gpg -o /etc/apt/keyrings/docker.asc
   sudo chmod a+r /etc/apt/keyrings/docker.asc

   echo \
     "deb [arch=$(dpkg --print-architecture) signed-by=/etc/apt/keyrings/docker.asc] https://download.docker.com/linux/ubuntu \
     $(. /etc/os-release && echo "${UBUNTU_CODENAME:-$VERSION_CODENAME}") stable" | \
     sudo tee /etc/apt/sources.list.d/docker.list > /dev/null

   sudo apt update
   sudo apt install -y docker-ce docker-ce-cli containerd.io docker-buildx-plugin docker-compose-plugin
   ```

3. **WSL 2 note (`iptables-legacy` and `dockerd`):** If you are running Ubuntu 24.04 under WSL 2 and `iptables` or `dockerd` needs legacy mode or manual startup:

   ```bash
   sudo update-alternatives --set iptables /usr/sbin/iptables-legacy
   sudo update-alternatives --set ip6tables /usr/sbin/ip6tables-legacy
   sudo service docker start || sudo dockerd &
   ```

   Verify Docker is ready before building:

   ```bash
   docker info > /dev/null && echo "Docker is ready"
   ```

> Note: Compiler toolchains and C++ libraries used by the daemon are installed inside the Docker image during `docker build`, so you do not need to install them on the host unless compiling outside Docker.

## Build the Image

From the repository root (`~/Canonical-TA-Proc-monitor`), build the Docker image:

```bash
cd ~/Canonical-TA-Proc-monitor
docker build -t proc-monitor:latest .
```

## Run the Container

Start the container with `--pid=host` so it joins the host PID namespace and reads host `/proc` entries rather than only processes isolated inside the container:

```bash
docker rm -f proc-monitor 2>/dev/null || true
docker run -d --name proc-monitor --pid=host -p 8080:8080 proc-monitor:latest
```

Verify the container is running:

```bash
docker ps --filter "name=proc-monitor"
```

## Interact with the Server

The server listens on `http://localhost:8080`.

### List and Filter Processes

```bash
curl -s "http://localhost:8080/v1/processes"
curl -s "http://localhost:8080/v1/processes?state=sleeping"
curl -s "http://localhost:8080/v1/processes?state=S&started_after=1735689600&started_before=1735776000"
```

### Inspect a Process by PID

```bash
curl -s "http://localhost:8080/v1/processes/1"
```

### Test Error Responses

```bash
curl -i -s "http://localhost:8080/v1/processes?started_before=abc"
curl -i -s "http://localhost:8080/v1/processes/0"
curl -i -s "http://localhost:8080/v1/processes/999999"
```

## Stop and Clean Up

```bash
docker stop proc-monitor && docker rm proc-monitor
```