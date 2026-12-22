---
doc_id: "THR-INTR-002"
doc_title: "Ecosystem Integration"
doc_version: "2.0.0"
doc_date: "2026-12-22"
doc_status: "Released"
project: "thread_system"
category: "INTR"
---

# Ecosystem Integration

## Position in kcenon Ecosystem

- **Tier:** 1 (Core Concurrency)
- **Lifecycle Status:** `active`
- **Role:** High-performance C++20 thread pools, DAG task scheduling, adaptive and lock-free queues, and cooperative cancellation.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./assets/diagrams/ecosystem-self-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="./assets/diagrams/ecosystem-self.svg">
  <img src="./assets/diagrams/ecosystem-self.svg" alt="kcenon 14-repository ecosystem topology highlighting thread_system">
</picture>

## Dependencies

| System | Requirement | Purpose |
|--------|-------------|---------|
| [common_system](https://github.com/kcenon/common_system) | Required | `IExecutor` / `IJob` interfaces, `Result<T>` error handling, shared patterns |

## Dependent Systems

| System | Relationship | How It Uses `thread_system` |
|--------|--------------|-----------------------------|
| [logger_system](https://github.com/kcenon/logger_system) | Optional (`LOGGER_USE_THREAD_SYSTEM`) | Shared thread pool for async log processing |
| [monitoring_system](https://github.com/kcenon/monitoring_system) | Required | Thread pool for async metric collection and background tasks |
| [database_system](https://github.com/kcenon/database_system) | Optional | Async query execution and connection pool workers |
| [network_system](https://github.com/kcenon/network_system) | Required | Worker pool and async I/O event dispatch |
| [messaging_system](https://github.com/kcenon/messaging_system) | Required | Concurrent message dispatch, broker workers, and pipelines |
| [file_trans_system](https://github.com/kcenon/file_trans_system) | Required | Parallel chunk transfer, compression, and encryption workers |
| [pacs_system](https://github.com/kcenon/pacs_system) | Required | Concurrent DICOM association and storage handling |
| [pacs_bridge](https://github.com/kcenon/pacs_bridge) | Integrated mode | Concurrent HL7/FHIR message routing and gateway workers |
| [dicom_viewer](https://github.com/kcenon/dicom_viewer) | Transitive (`pacs_system`) | Concurrency runtime via `pacs_system` |

## All Ecosystem Systems

| Tier | System | Status | Description | Repository |
|------|--------|--------|-------------|------------|
| 0 | common_system | `active` | C++20: Result<T>, IExecutor, ILogger, IMonitor, DI, EventBus | [Repo](https://github.com/kcenon/common_system) |
| 1 | **thread_system** *(Current)* | `active` | C++20: Thread pools, DAG scheduler, MPMC lock-free queues | [Repo](https://github.com/kcenon/thread_system) |
| 1 | container_system | `active` | C++20: Value containers, Binary/JSON/XML/MsgPack codecs | [Repo](https://github.com/kcenon/container_system) |
| 2 | logger_system | `active` | C++20: Async logging, encrypted rotating sinks, OTLP | [Repo](https://github.com/kcenon/logger_system) |
| 3 | monitoring_system | `active` | C++20: metric_factory, TLS buffers, tracing, health alerts | [Repo](https://github.com/kcenon/monitoring_system) |
| 3 | database_system | `active` | C++20: Unified DAL (PostgreSQL/SQLite/Mongo/Redis), pool | [Repo](https://github.com/kcenon/database_system) |
| 4 | network_system | `active` | C++20: Zero-Asio I/O, OpenSSL 3.5+ TLS, HTTP1-3/QUIC/gRPC | [Repo](https://github.com/kcenon/network_system) |
| 5 | messaging_system | `experimental` | C++20: Pub/sub, task queues, topic routing (ILogger DI) | [Repo](https://github.com/kcenon/messaging_system) |
| 5 | file_trans_system | `active` | C++20: Chunked transfer, LZ4, AES-256-GCM, sliding window | [Repo](https://github.com/kcenon/file_trans_system) |
| 5 | pacs_system | `active` | C++20: DICOM DIMSE, DICOMweb, codecs, WAL storage, XDS | [Repo](https://github.com/kcenon/pacs_system) |
| 6 | pacs_bridge | `active` | C++23: HL7 v2 MLLP / FHIR R4 (Subscription) to MWL/MPPS | [Repo](https://github.com/kcenon/pacs_bridge) |
| 6 | dicom_viewer | `active` | C++23: Crow REST/WS + React 18 viewer, RenderSessionManager | [Repo](https://github.com/kcenon/dicom_viewer) |
| Infra | vcpkg-registry | `active` | C++20: Public custom registry for Core 8 kcenon ports | [Repo](https://github.com/kcenon/vcpkg-registry) |
| Infra | dcmtk-docker | `active` | C++17: Debian trixie + DCMTK 3.6.9 5-service PACS peer | [Repo](https://github.com/kcenon/dcmtk-docker) |

## Ecosystem Overview

See [ECOSYSTEM_OVERVIEW.md](https://github.com/kcenon/common_system/blob/main/docs/ECOSYSTEM_OVERVIEW.md) for the complete dependency graph, version compatibility matrix, and vcpkg baseline guide.
