CC ?= gcc
CFLAGS ?= -std=c99 -O2 -Wall -Wextra -Werror

.PHONY: test test-c test-py clean

test: test-c test-py

test-c:
	$(CC) $(CFLAGS) firmware/test_bioedge_c99.c -lm -o firmware/test_bioedge_c99
	./firmware/test_bioedge_c99
	rm -f firmware/test_bioedge_c99

test-py:
	PYTHONPATH=bench python3 -m unittest discover -s bench -p "test_*.py" -v
	python3 bench/taf_auditor.py --telemetry profiles/sample_bioedge_v54_report.json

clean:
	rm -f firmware/test_bioedge_c99
