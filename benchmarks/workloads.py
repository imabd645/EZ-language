import sys


def sum_range(n):
    total = 0
    for i in range(1, n + 1):
        total += i
    return total


def fib(n):
    if n < 2:
        return n
    return fib(n - 1) + fib(n - 2)


def arrays():
    values = []
    for i in range(1, 100001):
        values.append(i)
    total = 0
    for i in range(100000):
        total += values[i]
    return total


def dictionaries():
    table, keys = {}, []
    for i in range(1000):
        key = "k" + str(i)
        keys.append(key)
        table[key] = i
    total = 0
    for i in range(200000):
        total += table[keys[i % 1000]]
    return total


def strings():
    parts = []
    for i in range(1, 100001):
        parts.append(str(i))
    return len(",".join(parts))


class Counter:
    def __init__(self):
        self.value = 0

    def add(self, n):
        self.value += n


def methods():
    counter = Counter()
    for i in range(1, 100001):
        counter.add(i)
    return counter.value


def workers():
    from threading import Thread

    results = [None] * 4

    def work(i):
        results[i] = sum_range(250000)

    threads = [Thread(target=work, args=(i,)) for i in range(4)]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    return sum(results)


cases = {
    "startup": lambda: 0,
    "arithmetic": lambda: sum_range(1000000),
    "recursion": lambda: fib(26),
    "arrays": arrays,
    "dictionaries": dictionaries,
    "strings": strings,
    "methods": methods,
    "serial": lambda: sum_range(250000) + sum_range(250000) + sum_range(250000) + sum_range(250000),
    "workers": workers,
}
print(cases[sys.argv[1]]())
