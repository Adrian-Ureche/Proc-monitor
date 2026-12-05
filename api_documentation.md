# Linux Node Process Monitor API

## Overview

Exposes process data from `/proc` over HTTP so you can list host processes, filter by state or start time, and inspect a single PID. The OpenAPI specification (`openapi.yaml`) can be validated in the Swagger Editor at https://editor.swagger.io/.

- **Base URL:** `http://localhost:8080` (the daemon binds `0.0.0.0:8080`)
- **Content-Type:** `application/json`
- Paths are exact: `/v1/processes/` (trailing slash) is not served.

---

## Process States

States come from `/proc/<pid>/stat` and map to lowercase names alongside the single-character kernel code:

| Code (`state_code`) | State (`state`) | Meaning |
| :--- | :--- | :--- |
| `R` | `running` | Running or waiting in the run queue |
| `S` | `sleeping` | Waiting in interruptible sleep |
| `D` | `disk-sleep` | Waiting in uninterruptible sleep (usually I/O) |
| `T` | `stopped` | Stopped by a job control signal |
| `t` | `tracing-stop` | Stopped while traced by a debugger |
| `Z` | `zombie` | Exited process not yet reaped by its parent |
| `X` | `dead` | Dead process (normally not seen) |
| `I` | `idle` | Idle kernel thread |
| `?` / other | `unknown` | Unmapped state code |

---

## Endpoints

### 1. List Processes

Lists processes visible in the current PID namespace, optionally filtered by state and start time.

- **Method:** `GET`
- **Path:** `/v1/processes`

#### Query Parameters

| Parameter | Type | Required | Description |
| :--- | :--- | :--- | :--- |
| `state` | `string` | No | Filter by state name (`running`, `sleeping`, `disk-sleep`, `stopped`, `tracing-stop`, `zombie`, `dead`, `idle`, `unknown`) or single-letter code (`R`, `S`, `D`, `T`, `t`, `Z`, `X`, `I`). Names and letter codes are case-insensitive, except `T` (stopped) and `t` (tracing-stop), which are distinct kernel states and must match exactly. Unrecognized values are not an error; they return `200` with an empty list. |
| `started_after` | `integer` | No | Minimum start time in Unix epoch seconds (inclusive). Processes whose `start_time` could not be estimated (`0`) are excluded when this is greater than `0`. |
| `started_before` | `integer` | No | Maximum start time in Unix epoch seconds (inclusive). |

#### Responses

- **`200 OK`** — JSON object with `count` and a `processes` array (including `count: 0` when nothing matches).
- **`400 Bad Request`** — `started_after` or `started_before` is not a valid integer.

#### Example Request

```bash
curl -s "http://localhost:8080/v1/processes?state=running&started_after=1735689600"
```

#### Example Response (`200 OK`)

```json
{
  "count": 2,
  "processes": [
    {
      "pid": 142,
      "ppid": 1,
      "name": "nginx",
      "state": "running",
      "state_code": "R",
      "start_time": 1735690120,
      "rss_kb": 18432
    },
    {
      "pid": 891,
      "ppid": 1,
      "name": "postgres",
      "state": "running",
      "state_code": "R",
      "start_time": 1735690455,
      "rss_kb": 65536
    }
  ]
}
```

#### Example Error Response (`400 Bad Request`)

```json
{
  "error": "invalid started_after timestamp"
}
```

`started_before` uses the same shape with `"invalid started_before timestamp"`.

---

### 2. Get Process by PID

Returns status, memory, start time, thread count, and command line for one PID.

- **Method:** `GET`
- **Path:** `/v1/processes/{pid}`

#### Path Parameters

| Parameter | Type | Required | Description |
| :--- | :--- | :--- | :--- |
| `pid` | `integer` | Yes | Positive 32-bit process ID (`1`–`2147483647`). |

#### Responses

- **`200 OK`** — Detailed process JSON object.
- **`400 Bad Request`** — `{pid}` is not an integer in `1`–`2147483647`.
- **`404 Not Found`** — No active process matches `{pid}` in `/proc`.

#### Example Request

```bash
curl -s "http://localhost:8080/v1/processes/142"
```

#### Example Response (`200 OK`)

```json
{
  "pid": 142,
  "ppid": 1,
  "name": "nginx",
  "state": "running",
  "state_code": "R",
  "start_time": 1735690120,
  "rss_kb": 18432,
  "threads": 4,
  "cmdline": "nginx: master process /usr/sbin/nginx -g daemon off;"
}
```

#### Example Error Response (`400 Bad Request`)

```json
{
  "error": "invalid pid"
}
```

#### Example Error Response (`404 Not Found`)

```json
{
  "error": "process not found"
}
```

---

## Schemas

### `ProcessSummary`

| Field | Type | Description |
| :--- | :--- | :--- |
| `pid` | `integer` | Process ID |
| `ppid` | `integer` | Parent process ID |
| `name` | `string` | Process name from `/proc/<pid>/stat` |
| `state` | `string` | Normalized process state name |
| `state_code` | `string` | Single-character state code from `/proc/<pid>/stat` |
| `start_time` | `integer` | Process start time in Unix epoch seconds (`0` when boot/uptime conversion fails) |
| `rss_kb` | `integer` | Resident memory (`VmRSS`) in KiB (`0` when unavailable) |

### `ProcessDetail`

Includes all `ProcessSummary` fields plus:

| Field | Type | Description |
| :--- | :--- | :--- |
| `threads` | `integer` | Number of threads (`num_threads` from `/proc/<pid>/stat`), floored at `1` |
| `cmdline` | `string` | Command line from `/proc/<pid>/cmdline` (falls back to `[name]` when empty) |