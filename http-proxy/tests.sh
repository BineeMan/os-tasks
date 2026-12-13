cd ../os-proxy-tests

./1-sequential.sh --port 8080 --url http://127.0.0.1:8000/5MB.bin --requests 10 --timeout 15
sleep 5
./2-concurrent-batches.sh --port 8080 --url http://127.0.0.1:8000/5MB.bin --requests 50 --timeout 15 --concurrency 20
sleep 5
./3-cache-invalidation.sh --port 8080 --url http://127.0.0.1:8000/5MB.bin --requests 10 --timeout 15
sleep 5
./4-parallel-clients.sh --port 8080 --url http://127.0.0.1:8000/5MB.bin --requests 500 --timeout 15
sleep 5
./5-incremental-interrupt.sh --port 8080 --url http://127.0.0.1:8000/50MB.bin --requests 30 --timeout 30