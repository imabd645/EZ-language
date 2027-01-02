"use strict";

function sumRange(n) {
    let total = 0;
    for (let i = 1; i <= n; i++) total += i;
    return total;
}

function fib(n) {
    if (n < 2) return n;
    return fib(n - 1) + fib(n - 2);
}

function arrays() {
    const values = [];
    for (let i = 1; i <= 100000; i++) values.push(i);
    let total = 0;
    for (let i = 0; i < 100000; i++) total += values[i];
    return total;
}

function dictionaries() {
    const table = new Map();
    const keys = [];
    for (let i = 0; i < 1000; i++) {
        const key = "k" + String(i);
        keys.push(key);
        table.set(key, i);
    }
    let total = 0;
    for (let i = 0; i < 200000; i++) total += table.get(keys[i % 1000]);
    return total;
}

function strings() {
    const parts = [];
    for (let i = 1; i <= 100000; i++) parts.push(String(i));
    return parts.join(",").length;
}

class Counter {
    constructor() { this.value = 0; }
    add(n) { this.value += n; }
}

function methods() {
    const counter = new Counter();
    for (let i = 1; i <= 100000; i++) counter.add(i);
    return counter.value;
}

function workers() {
    const {Worker, isMainThread, parentPort} = require("node:worker_threads");
    if (!isMainThread) {
        parentPort.postMessage(sumRange(250000));
        return;
    }
    let total = 0, count = 0;
    for (let i = 0; i < 4; i++) {
        const worker = new Worker(__filename, {argv: ["workers"]});
        worker.once("message", value => {
            total += value;
            if (++count === 4) console.log(total);
        });
    }
}

const cases = {
    startup: () => 0,
    arithmetic: () => sumRange(1000000),
    recursion: () => fib(26),
    arrays, dictionaries, strings, methods,
    serial: () => sumRange(250000) + sumRange(250000) + sumRange(250000) + sumRange(250000),
};
const name = process.argv[2];
if (name === "workers") workers();
else console.log(cases[name]());
