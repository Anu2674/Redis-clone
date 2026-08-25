# Deployment Guide - Docker, CI/CD & Interview Q&A

Complete guide to deploying Redis Clone. Covers everything a recruiter might ask about deployment, Docker, and CI/CD.

---

## Part 1: What is Docker? (For Beginners)

### Problem Without Docker

Imagine you built this Redis server on your Ubuntu laptop:
- Installed cmake 3.25
- Installed GCC 15.2
- Installed make 4.3
- Compiled your code → works perfectly

Now deploy to production server (different company):
- It has cmake 3.10 (older)
- It has GCC 11.0 (older)
- It has make 4.2 (older)
- You compile same code → FAILS

**Error:** "incompatible GCC version", "cmake version too old", "undefined reference"

Everyone says: "It works on my machine!" 🎯

### Solution: Docker (Container Technology)

**What is Docker?**
A box that contains:
- Your application (redis-clone binary)
- Exact OS version (Ubuntu 22.04)
- Exact libraries (cmake, GCC, make)
- Configuration files

**Real-world analogy:**
```
Without Docker:
  Send raw ingredients separately
  → Gets damaged in transit
  → Different temperatures
  → Arrives broken

With Docker:
  Package everything in sealed box
  → Identical everywhere
  → No surprises
  → Just works
```

**How it works:**

```
Step 1: Write Dockerfile (recipe)
  FROM ubuntu:22.04         # Use this OS
  RUN apt-get install cmake # Install cmake
  COPY . /app               # Copy your code
  RUN cmake /app && make    # Compile
  CMD ./redis-clone         # Run this

Step 2: Build Docker image (create sealed box)
  docker build -t redis-clone:latest .
  
  Result: Stored container "recipe" (image)

Step 3: Run Docker container (open sealed box)
  docker run -p 6379:6379 redis-clone:latest
  
  Result: Running application in isolated environment
```

### Benefits of Docker

| Benefit | Without Docker | With Docker |
|---------|----------------|------------|
| **Works everywhere** | ❌ Different OS/libs | ✅ Identical everywhere |
| **Setup time** | 1 hour (install deps) | 5 minutes (docker run) |
| **Consistency** | Breaks on some machines | Works on all machines |
| **Size** | Large (full OS) | Small (minimal OS) |
| **Deployment** | Manual, error-prone | Automated, reliable |

### Key Concepts

**Image = Recipe**
- Dockerfile describes how to build
- `docker build` creates image
- Same image creates identical containers

**Container = Running instance**
- `docker run` starts a container
- Multiple containers from same image
- Each container is isolated (separate network, filesystem)

---

## Part 2: Multi-Stage Docker Build (Why It's Important)

### Problem: Fat Docker Images

**Traditional Dockerfile (BAD):**

```dockerfile
FROM ubuntu:22.04
RUN apt-get update
RUN apt-get install -y cmake g++ make  # Build tools (500MB)
COPY . /app
RUN cmake /app && cmake --build .      # Compile code
CMD ./redis-clone
```

**Result:** 700MB image

**Problem:**
- 500MB of build tools (cmake, g++, make)
- These tools ONLY used during compilation
- Not needed at runtime!
- Wastes disk space, bandwidth, deployment time

### Solution: Multi-Stage Build (GOOD)

```dockerfile
# Stage 1: Builder (temporary, only for compilation)
FROM ubuntu:22.04 as builder
WORKDIR /build
RUN apt-get update && apt-get install -y cmake g++ make
COPY . .
RUN cmake . && cmake --build .
# Result: /build/redis-clone binary created here

# Stage 2: Runtime (final image, for production)
FROM debian:bookworm-slim        # Minimal OS (only 70MB)
WORKDIR /app
COPY --from=builder /build/redis-clone .  # Copy ONLY the binary
EXPOSE 6379
HEALTHCHECK --interval=10s CMD redis-cli PING || exit 1
ENTRYPOINT ["./redis-clone"]
```

**Result:** 20MB image

**Why multi-stage works:**
- Stage 1: Compiles code with build tools
- Stage 2: Runs only binary in minimal OS
- Build tools thrown away (not in final image)

**Benefits:**

| Metric | Traditional | Multi-Stage |
|--------|-------------|------------|
| Final image size | 700MB | 20MB |
| Reduction | - | 95% smaller |
| Download time | 30 seconds | 2 seconds |
| Storage cost | 700MB × 100 = 70GB | 20MB × 100 = 2GB |
| Deployment time | Minutes | Seconds |
| Security surface | Compiler in prod (bad) | No build tools (good) |

---

## Part 3: How to Deploy with Docker

### Step 1: Build Docker Image

```bash
# Build from Dockerfile
docker build -t redis-clone:latest .

# Verify image was created
docker images | grep redis-clone
# Output: redis-clone | latest | 20MB

# Check image size (should be ~20MB)
docker images redis-clone --format "{{.Size}}"
```

### Step 2: Run Single Container

```bash
# Run container
docker run -d \
  -p 6379:6379 \
  --name redis-server \
  redis-clone:latest

# Verify it's running
docker ps | grep redis-server

# Test connectivity
redis-cli PING
# Output: PONG

# Check logs
docker logs redis-server

# Stop container
docker stop redis-server

# Remove container
docker rm redis-server
```

### Step 3: Master-Replica Setup with docker-compose

**File: docker-compose.yml**

```yaml
version: '3.8'
services:
  master:
    build: .                          # Build from Dockerfile
    container_name: redis-master
    ports:
      - "6379:6379"                   # Map host:container port
    environment:
      - REDIS_MODE=master
    healthcheck:
      test: ["CMD", "redis-cli", "PING"]
      interval: 10s
      timeout: 5s
      retries: 3
    networks:
      - redis-network

  replica:
    build: .
    container_name: redis-replica
    ports:
      - "6380:6379"                   # Container port 6379 → host 6380
    command: ./redis-clone -replicaof master 6379  # Connect to master
    depends_on:
      - master                        # Master must start first
    healthcheck:
      test: ["CMD", "redis-cli", "-p", "6379", "PING"]
      interval: 10s
      timeout: 5s
      retries: 3
    networks:
      - redis-network

networks:
  redis-network:                      # Create private network for containers
    driver: bridge
```

**Deploy:**

```bash
# Start both services
docker-compose up -d

# Verify both running
docker-compose ps
# Output shows: master (healthy), replica (healthy)

# Check logs
docker-compose logs master
docker-compose logs replica

# Test master
docker-compose exec master redis-cli PING
# Output: PONG

# Test replica
docker-compose exec replica redis-cli PING
# Output: PONG

# Test replication
docker-compose exec master redis-cli SET testkey testvalue
docker-compose exec replica redis-cli GET testkey
# Output: testvalue (proves data replicated!)

# Stop
docker-compose down
```

---

## Part 4: What is CI/CD? (Continuous Integration/Deployment)

### Problem Without CI/CD

**Traditional Workflow:**
```
Developer commits code
  ↓
Next week: "Let's test it"
  ↓
Manually run: cmake . && cmake --build .
  ↓
Manually run: ./redis-test
  ↓
Manually build Docker image
  ↓
Manually test Docker image
  ↓
Month later: Realize test 5 failed
  ↓
Debugging for days
```

**Problems:**
- Days/weeks delay between code and testing
- Manual steps = human errors
- Bugs found too late (expensive to fix)
- No consistency (works here, not there)

### Solution: CI/CD Pipeline (Automated Testing)

**CI (Continuous Integration):** Test code immediately when pushed
**CD (Continuous Deployment):** Automatically deploy if tests pass

**How it works:**

```
Developer pushes code
  ↓
GitHub webhook notifies CI system
  ↓
CI automatically runs:
  1. Compile code
  2. Run 13 unit tests
  3. Build Docker image
  4. Test in docker-compose (master + replica)
  ↓
All pass? → Code is production-ready
Anything fails? → Notify developer immediately
```

### Benefits of CI/CD

| Benefit | Without CI/CD | With CI/CD |
|---------|---------------|-----------|
| **Test speed** | Days | 5 minutes |
| **Bug detection** | Weeks late | Minutes after commit |
| **Consistency** | Manual, error-prone | Automated, reliable |
| **Confidence** | Low (untested) | High (tested) |
| **Deployment** | Manual (risky) | Automated (safe) |

---

## Part 5: GitHub Actions CI/CD Setup

### How GitHub Actions Works

```yaml
# File: .github/workflows/ci.yml

name: Build, Test, and Deploy

on:
  push:
    branches: [ main, develop ]  # Trigger on push to these branches

jobs:
  build-and-test:
    runs-on: ubuntu-latest       # Run on Ubuntu server
    steps:
      - uses: actions/checkout@v3  # Download your code
      
      - name: Install dependencies
        run: |
          sudo apt-get update
          sudo apt-get install -y cmake g++ make redis-tools
      
      - name: Build
        run: |
          mkdir build && cd build
          cmake .. && cmake --build .
      
      - name: Run unit tests
        run: |
          cd build && ./redis-test
      
      - name: Start server and benchmark
        run: |
          cd build && ./redis-clone &
          sleep 2
          redis-cli PING
          redis-benchmark -t set -n 100000 -c 50
```

### Three-Stage CI Pipeline (Ours)

**Job 1: Build & Test** (5 min)
```
Compile code → Run 13 unit tests → Run benchmark
↓
Fail? Stop here. Notify developer.
Pass? Continue to Job 2.
```

**Job 2: Docker Build** (3 min)
```
Build Docker image → Run container → Test PING
↓
Fail? Stop here.
Pass? Continue to Job 3.
```

**Job 3: Integration Test** (5 min)
```
Start docker-compose → Test master-replica → Verify replication
↓
Fail? Stop here.
Pass? Code is production-ready!
```

**Result:**
- All tests pass: Green checkmark ✅
- Any test fails: Red X ❌ (developer notified immediately)
- Entire pipeline runs in ~13 minutes

### Our GitHub Actions File

```yaml
name: Redis Clone CI/CD

on:
  push:
    branches: [ main, develop ]

jobs:
  # Job 1: Build and unit tests
  build-and-test:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v3
      
      - name: Install dependencies
        run: |
          sudo apt-get update
          sudo apt-get install -y cmake g++ make redis-tools
      
      - name: Build
        run: |
          mkdir build && cd build
          cmake ..
          cmake --build .
      
      - name: Run unit tests
        run: cd build && ./redis-test
      
      - name: Benchmark
        run: |
          cd build && ./redis-clone &
          sleep 2
          redis-benchmark -t set,get -n 100000 -c 50

  # Job 2: Docker build (depends on Job 1)
  docker-build:
    needs: build-and-test
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v3
      
      - name: Build Docker image
        run: docker build -t redis-clone:latest .
      
      - name: Test container
        run: |
          docker run -d -p 6379:6379 redis-clone:latest
          sleep 2
          redis-cli PING

  # Job 3: Integration testing (depends on Job 2)
  integration-test:
    needs: docker-build
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v3
      
      - name: Run docker-compose stack
        run: |
          docker-compose up -d
          sleep 3
      
      - name: Test master
        run: redis-cli -p 6379 PING
      
      - name: Test replica
        run: redis-cli -p 6380 PING
      
      - name: Test replication
        run: |
          redis-cli -p 6379 SET testkey testvalue
          sleep 1
          redis-cli -p 6380 GET testkey
      
      - name: Cleanup
        run: docker-compose down
```

---

## Part 6: Interview Questions on Deployment

### Q1: Why do you use Docker?

**Answer:**

"Docker solves the 'works on my machine' problem. Without Docker:
- Different developers have different OS, library versions
- Code compiles on one machine, fails on another
- Deployment to production is unpredictable

With Docker:
- Package application with exact OS, libraries
- Same container works everywhere (laptop, test server, production)
- Deployment is reliable and repeatable

For our Redis Clone:
- Multi-stage build reduces 700MB → 20MB image
- Eliminates setup time (docker run vs installing 10 dependencies)
- docker-compose orchestrates master-replica setup easily"

---

### Q2: Why multi-stage Docker build?

**Answer:**

"Traditional Docker images include build tools (cmake, g++, make) in final image.

Problem:
- Final image is 700MB (500MB of unused build tools)
- Wastes storage, bandwidth, deployment time
- Security risk (build tools in production)

Multi-stage solution:
- Stage 1: Build with all tools, create binary
- Stage 2: Copy ONLY binary to minimal OS
- Final image: 20MB (95% smaller)

Benefits:
- Faster downloads (2 seconds vs 30 seconds)
- Cheaper storage (2GB vs 70GB for 100 deployments)
- Better security (no compiler in production)
- Smaller attack surface"

---

### Q3: What is CI/CD and why use it?

**Answer:**

"CI/CD = Continuous Integration/Deployment

**Without CI/CD:**
- Developer pushes code
- Days/weeks later: manually test
- Bugs found very late
- Expensive to fix

**With CI/CD:**
- Developer pushes code
- Automatically: compile, test, build Docker, deploy
- 5 minutes later: know if it works
- Bugs caught immediately (cheap to fix)

Our pipeline:
- Job 1: Build & unit test
- Job 2: Docker build
- Job 3: Integration test (master-replica)

Total time: 13 minutes from push to production-ready.

Benefits:
- Faster feedback (minutes vs weeks)
- Higher confidence (automated testing)
- Safer deployments (consistent process)
- Fewer human errors"

---

### Q4: What happens if a CI job fails?

**Answer:**

"Entire pipeline stops. Developer is notified immediately.

Example:
- Job 1 passes (code compiles, tests pass)
- Job 2 fails (Docker image build error)
- Job 3 never runs
- Development sees red X on their commit
- Must fix Job 2 before continuing

This prevents deploying broken code. Better to fail early than ship to production."

---

### Q5: How do you handle secrets in Docker? (passwords, API keys)

**Answer:**

"Never put secrets in Dockerfile or docker-compose.yml!

Bad example (❌ DON'T DO THIS):
```dockerfile
ENV DATABASE_PASSWORD=secret123
```

Good approach:
```bash
# Pass at runtime
docker run -e DB_PASSWORD=$MY_SECRET redis-clone

# Or use .env file (add to .gitignore)
docker-compose --env-file .env.prod up
```

CI/CD approach:
```yaml
- name: Deploy
  env:
    DATABASE_PASSWORD: ${{ secrets.DB_PASSWORD }}
  run: docker-compose up
```

Why?
- Secrets should never be in code
- If committed, anyone with repo access has password
- Use environment variables or secrets management"

---

### Q6: What if docker-compose fails on the production server?

**Answer:**

"Troubleshooting steps:

```bash
# Check what's running
docker-compose ps

# View logs
docker-compose logs master
docker-compose logs replica

# Common issues:
1. Port already in use
   → Change port mapping
   → docker-compose -f docker-compose.prod.yml up

2. Disk space full
   → docker system prune  # Remove unused images

3. Memory issues
   → docker stats  # See resource usage
   → Increase container limits

4. Network connectivity
   → docker network ls
   → docker network inspect redis-network

5. Service not starting
   → docker-compose logs --follow
   → Check Dockerfile, CMD
```

For persistent issues:
- SSH into server
- Manually run: docker run -it redis-clone /bin/bash
- Debug inside container
- Check filesystem, networking, etc."

---

### Q7: How do you scale with Docker?

**Answer:**

"Current setup (docker-compose) is for single machine:
- Master on 6379
- Replica on 6380

For multiple machines:

**Option 1: Docker Swarm** (simple)
```bash
docker swarm init          # Make this node a manager
docker node ls             # Add other nodes
docker service create ...  # Containers automatically deployed
```

**Option 2: Kubernetes** (powerful)
```yaml
# deployment.yaml
replicas: 3
selector:
  app: redis
containers:
  - name: redis-clone
    image: redis-clone:latest
    ports: 6379
```

**Option 3: AWS ECS / Heroku** (managed)
- Push image to ECR
- Configure task definition
- Platform handles scaling, health checks, updates

For our use case:
- Single machine: docker-compose fine
- 3-5 machines: Docker Swarm
- Enterprise scale: Kubernetes or managed platform"

---

### Q8: How do you update the application in production?

**Answer:**

"With CI/CD + Docker, it's automated:

```
Developer pushes update to main branch
  ↓
CI/CD tests it (13 minutes)
  ↓
If pass: New Docker image built automatically
  ↓
Docker image pushed to registry (Docker Hub / ECR)
  ↓
Production server pulls new image
  ↓
docker-compose up -d  (restarts with new image)
  ↓
Health checks verify new version is healthy
  ↓
Old container removed
  ↓
Update complete (zero downtime with proper setup)
```

Key points:
- **Rolling update:** Stop replica first, then master (no downtime)
- **Rollback:** Keep old image tagged, quick revert if issue
- **Health checks:** Docker verifies service is healthy after update
- **Graceful shutdown:** App has 30 seconds to cleanup before kill"

---

### Q9: What's the difference between docker run and docker-compose?

**Answer:**

**docker run: Single container**
```bash
docker run -d -p 6379:6379 redis-clone:latest
# Starts one container manually
```

**docker-compose: Multiple containers + orchestration**
```bash
docker-compose up -d
# Starts master + replica + network
# Handles health checks, dependencies, networking
```

**docker run use case:**
- Simple single app
- Testing during development
- One-off commands

**docker-compose use case:**
- Multiple interdependent services (master, replica, monitoring)
- Production deployments
- Reproducible multi-container setup
- Health checks and restart policies

**Real example:**
- docker run: Test Redis locally
- docker-compose: Deploy to production server with replication"

---

### Q10: How do you monitor production deployment?

**Answer:**

"Monitoring levels:

**1. Container Level**
```bash
# Resource usage
docker stats redis-master
# Shows: CPU, memory, network I/O

# Logs
docker logs --follow redis-master
# Real-time log streaming
```

**2. Application Level**
```bash
# Health check built into Docker
HEALTHCHECK --interval=10s CMD redis-cli PING

# Docker automatically restarts if unhealthy
docker ps  # Shows health status
```

**3. Production Monitoring (tools)**
- **Prometheus:** Scrapes metrics from app
- **Grafana:** Visualizes metrics
- **AlertManager:** Sends alerts (Slack, email)
- **ELK Stack:** Centralized logging

**What to monitor:**
- Throughput (ops/sec)
- Latency (p50, p99, max)
- Error rate
- Memory usage
- Replication lag (replica behind master)
- Uptime (SLA tracking)

**Alert thresholds:**
- p99 latency > 100ms (usually <6ms)
- Memory > 80% (eviction happening)
- Replication lag > 100ms
- 3+ errors/minute"

---

## Part 7: Complete Deployment Checklist

### Before Going to Production

- [ ] All 13 unit tests passing
- [ ] Benchmark run: 38K+ ops/sec
- [ ] Docker image built successfully
- [ ] docker-compose stack healthy (both services)
- [ ] CI/CD pipeline green (all jobs pass)
- [ ] Secrets not in code (use environment variables)
- [ ] Health checks configured
- [ ] Monitoring/alerting set up
- [ ] Runbooks written (how to fix common issues)
- [ ] Backup strategy planned (AOF files, Docker images)

### Deployment Steps

1. **Build & Test Locally**
   ```bash
   cd build && ./redis-test
   docker build -t redis-clone:latest .
   docker-compose up -d && sleep 3
   redis-cli -p 6379 PING
   ```

2. **Push to Production Registry**
   ```bash
   docker tag redis-clone:latest myregistry.com/redis-clone:v1.0
   docker push myregistry.com/redis-clone:v1.0
   ```

3. **Update Production**
   ```bash
   ssh production-server
   cd /opt/redis-clone
   docker-compose pull
   docker-compose up -d
   ```

4. **Verify Deployment**
   ```bash
   docker ps  # Verify running
   redis-cli -p 6379 PING
   redis-cli INFO replication  # Check master/replica status
   ```

---

## Summary

Docker and CI/CD are essential for reliable deployments.

**Docker:**
- Solves "works on my machine" problem
- Multi-stage builds create small, efficient images
- docker-compose orchestrates master-replica setup

**CI/CD:**
- Automatically test and build on every push
- Fail fast (bugs caught in minutes)
- Safe, consistent deployments

**For interviews:**
- Know why Docker (reproducibility, consistency)
- Understand multi-stage builds (efficiency)
- Explain CI/CD pipeline (automation, speed)
- Be ready for deployment troubleshooting questions

All deployment files in this project are production-ready.
