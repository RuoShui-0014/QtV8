// QBS 大量请求性能测试
class QBSLoadTester {
    constructor() {
        this.stats = {
            totalRequests: 0,
            successCount: 0,
            failCount: 0,
            totalTime: 0,
            totalBytes: 0,
            minTime: Infinity,
            maxTime: 0,
            avgTime: 0,
            requestsPerSecond: 0,
            bytesPerSecond: 0,
            errors: []
        };
    }

    // 获取时间戳
    now() {
        if (typeof process !== 'undefined' && process.hrtime) {
            const [s, ns] = process.hrtime();
            return s * 1000 + ns / 1000000;
        }
        return Date.now();
    }

    // 格式化
    formatTime(ms) {
        if (ms < 1000) return ms.toFixed(2) + 'ms';
        return (ms / 1000).toFixed(2) + 's';
    }

    formatBytes(bytes) {
        if (bytes < 1024) return bytes + 'B';
        if (bytes < 1024 * 1024) return (bytes / 1024).toFixed(2) + 'KB';
        return (bytes / (1024 * 1024)).toFixed(2) + 'MB';
    }

    // 单个请求
    makeRequest(url, index) {
        return new Promise((resolve) => {
            const req = new Request();
            const startTime = this.now();
            let totalBytes = 0;
            let firstByteTime = 0;

            req.onloadstart = () => {
                // 请求开始
            };

            req.onprogress = (str, size) => {
                if (firstByteTime === 0 && size > 0) {
                    firstByteTime = this.now();
                }
                totalBytes += size;
            };

            req.onload = (resp) => {
                const endTime = this.now();
                const requestTime = endTime - startTime;

                // 更新统计
                this.stats.totalRequests++;
                this.stats.successCount++;
                this.stats.totalTime += requestTime;
                this.stats.totalBytes += totalBytes;
                this.stats.minTime = Math.min(this.stats.minTime, requestTime);
                this.stats.maxTime = Math.max(this.stats.maxTime, requestTime);

                resolve({
                    success: true,
                    time: requestTime,
                    bytes: totalBytes,
                    ttfb: firstByteTime ? firstByteTime - startTime : 0,
                    index: index
                });
            };

            req.onerror = (error) => {
                const endTime = this.now();
                const requestTime = endTime - startTime;

                this.stats.totalRequests++;
                this.stats.failCount++;
                this.stats.errors.push({ index, error: String(error), time: requestTime });
                this.stats.totalTime += requestTime;

                resolve({
                    success: false,
                    time: requestTime,
                    bytes: totalBytes,
                    error: String(error),
                    index: index
                });
            };

            req.onloadend = () => {
                // 请求结束
            };

            try {
                req.open('GET', url);
                req.send();
            } catch (error) {
                this.stats.totalRequests++;
                this.stats.failCount++;
                this.stats.errors.push({ index, error: String(error) });
                resolve({
                    success: false,
                    error: String(error),
                    index: index
                });
            }
        });
    }

    // 顺序测试（一个个请求）
    async sequentialTest(url, count) {
        console.log(`\n📊 顺序测试: ${count} 个请求`);
        console.log('-'.repeat(50));

        const startTime = this.now();

        for (let i = 0; i < count; i++) {
            const result = await this.makeRequest(url, i);

            if (i % 10 === 0 || i === count - 1) {
                const elapsed = this.now() - startTime;
                const progress = ((i + 1) / count * 100).toFixed(1);
                console.log(`  进度: ${progress}% (${i + 1}/${count}) - 耗时: ${this.formatTime(elapsed)}`);
            }
        }

        const totalTime = this.now() - startTime;
        this.printResults(totalTime, '顺序');
    }

    // 并发测试（同时发多个）
    async concurrentTest(url, totalCount, concurrency) {
        console.log(`\n📊 并发测试: ${totalCount} 个请求, 并发数 ${concurrency}`);
        console.log('-'.repeat(50));

        const startTime = this.now();
        let completed = 0;
        let currentIndex = 0;

        return new Promise((resolve) => {
            const sendBatch = async () => {
                while (currentIndex < totalCount && completed < totalCount) {
                    const batch = [];
                    const batchSize = Math.min(concurrency, totalCount - currentIndex);

                    for (let i = 0; i < batchSize; i++) {
                        batch.push(this.makeRequest(url, currentIndex++));
                    }

                    await Promise.all(batch);
                    completed += batchSize;

                    const elapsed = this.now() - startTime;
                    const progress = ((completed / totalCount) * 100).toFixed(1);
                    const currentRPS = completed / (elapsed / 1000);
                    console.log(`  进度: ${progress}% (${completed}/${totalCount}) - RPS: ${currentRPS.toFixed(2)}`);
                }

                const totalTime = this.now() - startTime;
                this.printResults(totalTime, '并发');
                resolve();
            };

            sendBatch();
        });
    }

    // 快速并发测试（一次性发出所有请求）
    async burstTest(url, count) {
        console.log(`\n📊 爆发测试: 同时发出 ${count} 个请求`);
        console.log('-'.repeat(50));

        const startTime = this.now();
        const promises = [];

        for (let i = 0; i < count; i++) {
            promises.push(this.makeRequest(url, i));
        }

        // 等待所有请求完成
        const results = await Promise.all(promises);
        const totalTime = this.now() - startTime;

        this.printResults(totalTime, '爆发');
    }

    // 持续负载测试
    async sustainedTest(url, duration) {
        console.log(`\n📊 持续负载测试: ${this.formatTime(duration)}`);
        console.log('-'.repeat(50));

        const startTime = this.now();
        let requestCount = 0;
        let activeRequests = 0;
        const maxConcurrent = 10;

        return new Promise((resolve) => {
            const sendRequest = () => {
                if (this.now() - startTime >= duration) {
                    if (activeRequests === 0) {
                        const totalTime = this.now() - startTime;
                        this.printResults(totalTime, '持续负载');
                        resolve();
                    }
                    return;
                }

                activeRequests++;
                requestCount++;

                this.makeRequest(url, requestCount).then(() => {
                    activeRequests--;

                    if (this.now() - startTime < duration) {
                        // 立即发送下一个请求保持负载
                        sendRequest();
                    } else if (activeRequests === 0) {
                        const totalTime = this.now() - startTime;
                        this.printResults(totalTime, '持续负载');
                        resolve();
                    }
                });
            };

            // 启动初始请求
            for (let i = 0; i < maxConcurrent; i++) {
                sendRequest();
            }
        });
    }

    // 打印结果
    printResults(totalTime, testType) {
        const s = this.stats;
        s.avgTime = s.totalRequests > 0 ? s.totalTime / s.totalRequests : 0;
        s.requestsPerSecond = totalTime > 0 ? s.totalRequests / (totalTime / 1000) : 0;
        s.bytesPerSecond = totalTime > 0 ? s.totalBytes / (totalTime / 1000) : 0;

        console.log('\n' + '='.repeat(50));
        console.log(`📈 ${testType}测试结果`);
        console.log('='.repeat(50));
        console.log(`总请求数: ${s.totalRequests}`);
        console.log(`成功: ${s.successCount}`);
        console.log(`失败: ${s.failCount}`);
        console.log(`成功率: ${s.totalRequests > 0 ? (s.successCount / s.totalRequests * 100).toFixed(2) : 0}%`);
        console.log('');
        console.log(`总耗时: ${this.formatTime(totalTime)}`);
        console.log(`平均响应时间: ${this.formatTime(s.avgTime)}`);
        console.log(`最快响应: ${this.formatTime(s.minTime)}`);
        console.log(`最慢响应: ${this.formatTime(s.maxTime)}`);
        console.log('');
        console.log(`吞吐量: ${s.requestsPerSecond.toFixed(2)} req/s`);
        console.log(`数据传输: ${this.formatBytes(s.bytesPerSecond)}/s`);
        console.log(`总数据量: ${this.formatBytes(s.totalBytes)}`);

        if (s.errors.length > 0) {
            console.log(`\n❌ 错误列表 (前5个):`);
            s.errors.slice(0, 5).forEach(err => {
                console.log(`  - 请求 #${err.index}: ${err.error}`);
            });
            if (s.errors.length > 5) {
                console.log(`  ... 还有 ${s.errors.length - 5} 个错误`);
            }
        }

        console.log('='.repeat(50));
    }

    // 重置统计
    reset() {
        this.stats = {
            totalRequests: 0,
            successCount: 0,
            failCount: 0,
            totalTime: 0,
            totalBytes: 0,
            minTime: Infinity,
            maxTime: 0,
            avgTime: 0,
            requestsPerSecond: 0,
            bytesPerSecond: 0,
            errors: []
        };
    }

    // 运行完整测试
    async runFullTest(url, options = {}) {
        const config = {
            sequential: options.sequential || 50,
            concurrent: options.concurrent || 100,
            concurrency: options.concurrency || 10,
            burst: options.burst || 50,
            sustained: options.sustained || 5000
        };

        console.log('🚀 QBS 大量请求性能测试');
        console.log('='.repeat(50));
        console.log(`目标: ${url}`);
        console.log(`测试配置:`);
        console.log(`  顺序测试: ${config.sequential} 个请求`);
        console.log(`  并发测试: ${config.concurrent} 个请求 (并发 ${config.concurrency})`);
        console.log(`  爆发测试: ${config.burst} 个请求同时发出`);
        console.log(`  持续负载: ${this.formatTime(config.sustained)}`);
        console.log('='.repeat(50));

        // 顺序测试
        this.reset();
        await this.sequentialTest(url, config.sequential);

        // 并发测试
        this.reset();
        await this.concurrentTest(url, config.concurrent, config.concurrency);

        // 爆发测试
        this.reset();
        await this.burstTest(url, config.burst);

        // 持续负载测试
        this.reset();
        await this.sustainedTest(url, config.sustained);

        console.log('\n✅ 所有测试完成');
    }
}

// 使用示例
async function main() {
    const tester = new QBSLoadTester();

    // 运行完整测试
    await tester.runFullTest('https://www.baidu.com/', {
        sequential: 50,      // 顺序测试 50 个请求
        concurrent: 100,     // 并发测试 100 个请求
        concurrency: 10,     // 并发数 10
        burst: 50,           // 爆发测试 50 个请求
        sustained: 5000      // 持续负载 5 秒
    });

    // 或者单独运行某个测试
    // const tester2 = new QBSLoadTester();
    // await tester2.concurrentTest('https://www.baidu.com/', 1000, 20);
    // tester2.reset();
    // await tester2.burstTest('https://www.baidu.com/', 100);
}

// 运行测试
if (typeof main === 'function') {
    main().catch(console.error);
}