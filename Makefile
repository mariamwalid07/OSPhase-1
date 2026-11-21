build:
	gcc process_generator.c -o process_generator.out
	gcc clk.c -o clk.out
	gcc scheduler.c hpf.c sjf.c rr.c readyqueue.c logger.c perf.c -o scheduler.out -lm
	gcc process.c -o process.out
	gcc test_generator.c -o test_generator.out

clean:
	rm -f *.out scheduler.log scheduler.perf keyfile

all: clean build

run:
	./process_generator.out
