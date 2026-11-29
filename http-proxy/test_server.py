from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import os, time

os.chdir("/tmp/proxy-test-files")

class ThrottledHandler(SimpleHTTPRequestHandler):
    def copyfile(self, source, outputfile):
        while True:
            chunk = source.read(65536)
            if not chunk:
                break
            outputfile.write(chunk)
            outputfile.flush()
            time.sleep(0.015)

ThreadingHTTPServer(("127.0.0.1", 9000), ThrottledHandler).serve_forever()
