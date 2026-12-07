# Многопоточный кэширующий HTTP-прокси (C++20)

Многопоточный кэширующий HTTP/1.0-прокси-сервер, построенный на неблокирующем вводе-выводе (`poll`), конечных автоматах сессий и потоковом кэше с поддержкой паттерна Singleflight.

---
```text
[ Внешние клиенты (HTTP/1.0) ]
                                      │
                                      ▼ (accept4)
┌─────────────────────────────────────────────────────────────────────────┐
│ Main Thread: acceptor_loop_ (EventLoop)                                 │
│  • listener_ (TCP :8080, NONBLOCK)   • signal_handler_ (signalfd)       │
└──────────────┬──────────────────────────────────────────────────────────┘
               │ Round-Robin: target_loop.post(...)
               ▼
┌─────────────────────────────────────┐    ┌──────────────────────────────┐
│ Client Worker Pool (N потоков)      │    │ CacheGCWorker (1 поток)      │
│  • EventLoop[0..N-1]                │    │  • Спит на condition_variable│
│  • Множество ClientSession на поток │    │  • Расширение сегмента / LRU │
└──────────────┬──────────────────────┘    └──────────────┬───────────────┘
               │ acquireOrCreate() / subscribe()          │ runMaintenanceCycle()
               ▼                                          ▼
┌─────────────────────────────────────────────────────────────────────────┐
│ CacheManager & CacheEntry (Потокобезопасный Pub-Sub кэш + Singleflight) │
│  • Хранит заголовки и чанки тела в RAM (с контролем TTL и LRU)          │
│  • Режим Bypassed (pass-through) для ответов != 200 или > cache-max-size│
└──────────────┬──────────────────────────────────────────────────────────┘
               │ post() (если is_leader == true)
               ▼
┌─────────────────────────────────────┐    ┌──────────────────────────────┐
│ Upstream I/O Thread (1 поток)       │◄──►│ DnsResolver Pool (4 потока)  │
│  • upstream_loop_ (EventLoop)       │    │  • Блокирующий getaddrinfo() │
│  • Все UpstreamSession + Watchdog   │    │  • Возврат через loop.post() │
└──────────────┬──────────────────────┘    └──────────────────────────────┘
               │ Неблокирующий TCP connect / send / recv
               ▼
                        [ Целевые HTTP-серверы ]
```

## 1. Архитектура и взаимодействие модулей

Сервер спроектирован по паттерну **Reactor** и разделяет обработку соединений между специализированными группами потоков:

### Модули проекта
* **`core/`** - жизненный цикл приложения:
  * `Config` - парсинг и валидация CLI-параметров (`getopt_long`).
  * `Logger` - потокобезопасное логирование (`DEBUG`, `LOG`, `NOTICE`, `WARN`, `ERROR`) с фиксацией ID потока, сокета и URL.
  * `SignalHandler` - перехват `SIGINT` и `SIGTERM` через `signalfd` для безопасного `graceful shutdown`.
  * `ProxyServer` - оркестратор потоков, ограничитель активных сессий (`503 Service Unavailable`) и координатор поэтапного завершения.
* **`net/`** - сетевой слой и конечные автоматы:
  * `Socket` - RAII-обёртка над неблокирующим файловым дескриптором.
  * `EventLoop` - цикл событий на `poll()` с межпоточной очередью задач (`eventfd`) и мин-кучей таймеров (`runAfter`).
  * `DnsResolver` - фоновый пул потоков для неблокирующего разрешения доменных имён через `getaddrinfo()`.
  * `ClientSession` и `UpstreamSession` - неблокирующие конечные автоматы клиентских и серверных соединений (включая 10-секундный watchdog-таймаут для `504 Gateway Timeout`).
* **`http/`** - разбор и генерация HTTP-сообщений:
  * `HttpRequestParser` / `HttpResponseParser` / `ChunkedDecoder` - инкрементальные парсеры запросов (лимит заголовков 16 КБ), ответов (сохранение MIME-типа `Content-Type` и редиректов `3xx`) и декодер `Transfer-Encoding: chunked`.
  * `HttpBuilder` - генератор стандартных ответов об ошибках (`400`, `500`, `502`, `503`, `504`).
* **`cache/`** - потоковый кэш в оперативной памяти:
  * `CacheEntry` - потоковый буфер ресурса с подсчётом активных читателей (`active_readers_`), подпиской клиентских `EventLoop` и режимом обхода (`Bypassed`) для ответов не-`200` или ресурсов больше `--cache-max-size`.
  * `CacheManager` - потокобезопасная хэш-таблица `URL -> CacheEntry` со списком LRU и механизмом схлопывания параллельных запросов (Singleflight).
  * `CacheGCWorker` - фоновый поток динамического расширения сегмента кэша и вытеснения устаревших записей.

### Ключ кеша
В качестве ключа кэша используется нормализованный канонический URL в нижнем регистре имени хоста:
```text
http://<host>[:<port>]<path>[?<query>]
```
* Порт `:80` опускается при нормализации
* Параметры запроса (`?page=2&sort=asc`) **входят в ключ кэша**.
* Кэшируются только успешные ответы `HTTP 200` на запросы `GET`. Методы `POST`, `PUT`, `DELETE`, `HEAD`, редиректы `3xx` и ответы с ошибками транслируются клиенту напрямую без кэширования.

---

## 2. Требования и сборка
1. **Стандартная сборка (Release / Debug):**
   ```bash
   cmake -B build
   cmake --build build -j
   ```
   Исполняемый файл: `./build/http_proxy`.

2. **Сборка с ThreadSanitizer:**
   ```bash
   cmake -B build-tsan -DENABLE_TSAN=ON
   cmake --build build-tsan -j
   ```
   Исполняемый файл: `./build-tsan/http_proxy`.

3. **Сборка с AddressSanitizer + UBSan:**
   ```bash
   cmake -B build-asan -DENABLE_ASAN=ON
   cmake --build build-asan -j
   ```

---

## 3. Настройка и запуск

### Параметры командной строки (CLI)

| Флаг | Короткий | Описание | По умолчанию |
| :--- | :---: | :--- | :---: |
| `--port <port>` | `-p` | TCP-порт, на котором прокси принимает подключения (`1..65535`) | `8080` |
| `--max-client-threads <num>` | `-t` | Количество потоков в пуле клиентских `EventLoop` (`1..1024`) | `4` |
| `--cache-initial-size <size>` | - | Начальный лимит памяти кэша (в байтах или с суффиксами `K`, `M`, `G`) | `1M` |
| `--cache-max-size <size>` | - | Максимальный размер кэша (в байтах или с суффиксами `K`, `M`, `G`) | `10M` |
| `--cache-ttl <seconds>` | - | Время жизни записи кэша после завершения её загрузки (в секундах) | `5` |
| `--help` | `-h` | Вывод справки по флагам и завершение работы | - |

### Примеры запуска

Запуск с настройками по умолчанию (порт `8080`, `4` клиентских потока, кэш `1 МБ` $\rightarrow$ `10 МБ`, `TTL 5 с`):
```bash
./build/http_proxy
```

Запуск с увеличенным кэшем для крупных файлов и `8` рабочими потоками:
```bash
./build/http_proxy -p 8080 -t 8 --cache-initial-size 16M --cache-max-size 128M --cache-ttl 10
```

### Корректное завершение
Для остановки сервера отправьте сигнал `SIGINT` (`Ctrl+C`) или `SIGTERM`:
```bash
kill -TERM $(pidof http_proxy)
```
Сервер последовательно закроет слушающий сокет, завершит активные клиентские и серверные сессии, остановит фоновые потоки и освободит всю выделенную память, зафиксировав каждый этап в логе:
* `Received shutdown signal (SIGINT)`
* `All connections closed`
* `All threads have finished`
* `Proxy finished`

---

## 4. Использование и тестирование

### Проверка через `curl`
```bash
# Обычный GET-запрос через прокси
curl -i -x http://127.0.0.1:8080 http://weather.nsu.ru/

# Проверка трансляции редиректов 3xx без автоматического перехода
curl -i -x http://127.0.0.1:8080 http://gramota.ru/

# Проверка параллельной загрузки (Singleflight)
seq 1 20 | xargs -P 20 -I {} curl -s -o /dev/null -w "%{http_code}\n" -x http://127.0.0.1:8080 http://weather.nsu.ru/
```

### Запуск автоматических тестов (`os-proxy-tests`)
```bash
./1-sequential.sh --port 8080 --url http://127.0.0.1:8000/5MB.bin --requests 10 --timeout 15
./2-concurrent-batches.sh --port 8080 --url http://127.0.0.1:8000/5MB.bin --requests 50 --timeout 15 --concurrency 20
./3-cache-invalidation.sh --port 8080 --url http://127.0.0.1:8000/5MB.bin --requests 10 --timeout 15
./4-parallel-clients.sh --port 8080 --url http://127.0.0.1:8000/5MB.bin --requests 500 --timeout 15
./5-incremental-interrupt.sh --port 8080 --url http://127.0.0.1:8000/50MB.bin --requests 30 --timeout 30

```

### Проверка утечек памяти (Valgrind Memcheck)
```bash
valgrind --leak-check=full --show-leak-kinds=all --track-origins=yes \
    ./build/http_proxy -p 8080 -t 4
```
После нагрузки и остановки по `Ctrl+C` в отчёте Valgrind должно быть:
`definitely lost: 0 bytes` и `indirectly lost: 0 bytes`.

### Проверка гонок данных (ThreadSanitizer)
```bash
./build-tsan/http_proxy -p 8080 -t 4 --cache-initial-size 10M --cache-max-size 100M --cache-ttl 5
```
При прогоне параллельных тестов и завершении по `SIGINT` инструмент не должен фиксировать ни одного предупреждения `data race` или `deadlock`.