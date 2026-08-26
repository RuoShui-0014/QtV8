// QBS 性能测试套件
class QBSPerformanceTester {
    constructor() {
        this.testResults = [];
        this.currentTest = null;
        this.summary = {
            totalTests: 0,
            passedTests: 0,
            failedTests: 0,
            totalRequests: 0,
            totalTime: 0,
            totalBytes: 0,
            averageSpeed: 0,
            successRate: 0
        };
    }

    // 获取高精度时间戳
    getTimestamp() {
        // 优先使用 process.hrtime 获取更高精度
        if (typeof process !== 'undefined' && process.hrtime) {
            const [seconds, nanoseconds] = process.hrtime();
            return seconds * 1000 + nanoseconds / 1000000; // 转换为毫秒
        }
        return Date.now();
    }

    // 格式化字节数
    formatBytes(bytes) {
        if (bytes === 0) return '0 B';
        const k = 1024;
        const sizes = ['B', 'KB', 'MB', 'GB', 'TB'];
        const i = Math.floor(Math.log(bytes) / Math.log(k));
        return parseFloat((bytes / Math.pow(k, i)).toFixed(2)) + ' ' + sizes[i];
    }

    // 格式化时间
    formatTime(ms) {
        if (ms < 1) return ms.toFixed(3) + ' ms';
        if (ms < 1000) return ms.toFixed(2) + ' ms';
        if (ms < 60000) return (ms / 1000).toFixed(2) + ' s';
        return (ms / 60000).toFixed(2) + ' min';
    }

    // 单个请求性能测试
    async testSingleRequest(url, options = {}) {
        const testId = `TEST-${Date.now()}-${Math.random().toString(36).substr(2, 6)}`;
        const testResult = {
            id: testId,
            url: url,
            method: options.method || 'GET',
            startTime: 0,
            endTime: 0,
            connectionTime: 0,
            firstByteTime: 0,
            ttfb: 0,
            totalTime: 0,
            totalBytes: 0,
            loadedBytes: 0,
            speed: 0,
            progressEvents: [],
            error: null,
            success: false,
            headers: options.headers || {},
            body: options.body || null
        };

        this.currentTest = testResult;
        this.testResults.push(testResult);
        this.summary.totalTests++;

        console.log('\n' + '='.repeat(70));
        console.log(`🔬 测试请求 #${this.summary.totalTests}: ${options.method || 'GET'} ${url}`);
        console.log('='.repeat(70));

        return new Promise((resolve) => {
            const req = new Request();
            const self = this;

            // 请求开始
            req.onloadstart = () => {
                testResult.startTime = self.getTimestamp();
                testResult.connectionTime = testResult.startTime;
                console.log(`[${self.formatTime(0)}] 请求已启动`);
            };

            // 请求进度
            req.onprogress = (str, size) => {
                const currentTime = self.getTimestamp();

                // 记录首字节时间
                if (testResult.firstByteTime === 0 && size > 0) {
                    testResult.firstByteTime = currentTime;
                    testResult.ttfb = currentTime - testResult.startTime;
                    console.log(`[${self.formatTime(testResult.ttfb)}] 收到首字节 (TTFB)`);
                }

                // 记录进度
                testResult.loadedBytes += size;
                testResult.progressEvents.push({
                    time: currentTime,
                    bytes: size,
                    totalLoaded: testResult.loadedBytes,
                    timeSinceStart: currentTime - testResult.startTime
                });

                console.log(`[${self.formatTime(currentTime - testResult.startTime)}] 数据块: ${self.formatBytes(size)} (总计: ${self.formatBytes(testResult.loadedBytes)})`);
            };

            // 请求完成
            req.onload = (resp) => {
                testResult.endTime = self.getTimestamp();
                testResult.totalTime = testResult.endTime - testResult.startTime;
                testResult.totalBytes = testResult.loadedBytes;
                testResult.success = true;

                if (testResult.totalTime > 0 && testResult.totalBytes > 0) {
                    testResult.speed = testResult.totalBytes / (testResult.totalTime / 1000);
                }

                console.log(`[${self.formatTime(testResult.totalTime)}] 请求完成`);
                console.log(`  ✓ 状态: 成功`);
                console.log(`  ✓ 数据量: ${self.formatBytes(testResult.totalBytes)}`);
                console.log(`  ✓ 耗时: ${self.formatTime(testResult.totalTime)}`);
                console.log(`  ✓ 速度: ${self.formatBytes(testResult.speed)}/s`);
            };

            // 请求错误
            req.onerror = (error) => {
                testResult.endTime = self.getTimestamp();
                testResult.totalTime = testResult.endTime - testResult.startTime;
                testResult.error = error;
                testResult.success = false;

                console.log(`[${self.formatTime(testResult.totalTime)}] 请求失败`);
                console.log(`  ✗ 错误: ${error}`);
            };

            // 请求结束
            req.onloadend = () => {
                testResult.endTime = self.getTimestamp();
                if (testResult.totalTime === 0) {
                    testResult.totalTime = testResult.endTime - testResult.startTime;
                }

                // 更新汇总信息
                self.summary.totalRequests++;
                if (testResult.success) {
                    self.summary.passedTests++;
                } else {
                    self.summary.failedTests++;
                }
                self.summary.totalTime += testResult.totalTime;
                self.summary.totalBytes += testResult.totalBytes;

                console.log(`[${self.formatTime(testResult.totalTime)}] 请求结束`);
                self.printTestResult(testResult);
                resolve(testResult);
            };

            // 发送请求
            try {
                req.open(options.method || 'GET', url);

                if (options.headers) {
                    // 如果支持设置请求头
                    for (const [key, value] of Object.entries(options.headers)) {
                        if (req.setRequestHeader) {
                            req.setRequestHeader(key, value);
                        }
                    }
                }

                if (testResult.body && (testResult.method === 'POST' || testResult.method === 'PUT')) {
                    req.send(testResult.body);
                } else {
                    req.send();
                }
            } catch (error) {
                testResult.error = error;
                testResult.success = false;
                console.log(`  ✗ 请求发送失败: ${error}`);
                resolve(testResult);
            }
        });
    }

    // 打印单个测试结果
    printTestResult(result) {
        console.log('\n' + '-'.repeat(70));
        console.log('📊 测试结果详情');
        console.log('-'.repeat(70));

        console.log('⏱️  时间指标:');
        console.log(`  连接时间: ${this.formatTime(result.connectionTime)}`);
        console.log(`  首字节时间 (TTFB): ${this.formatTime(result.ttfb)}`);
        console.log(`  总耗时: ${this.formatTime(result.totalTime)}`);

        console.log('\n📦 数据指标:');
        console.log(`  总数据量: ${this.formatBytes(result.totalBytes)}`);
        if (result.speed > 0) {
            console.log(`  平均速度: ${this.formatBytes(result.speed)}/s`);
        }
        console.log(`  进度事件数: ${result.progressEvents.length}`);

        if (result.error) {
            console.log('\n❌ 错误信息:');
            console.log(`  ${result.error}`);
        }

        // 性能评级
        this.ratePerformance(result);
    }

    // 性能评级
    ratePerformance(result) {
        if (!result.success) {
            console.log('\n评级: ❌ 失败');
            return;
        }

        let score = 100;
        const issues = [];

        // TTFB 评级
        if (result.ttfb > 1000) {
            score -= 30;
            issues.push(`TTFB 过高 (${this.formatTime(result.ttfb)})`);
        } else if (result.ttfb > 500) {
            score -= 15;
            issues.push(`TTFB 较慢 (${this.formatTime(result.ttfb)})`);
        }

        // 总时间评级
        if (result.totalTime > 5000) {
            score -= 30;
            issues.push(`总耗时过长 (${this.formatTime(result.totalTime)})`);
        } else if (result.totalTime > 2000) {
            score -= 15;
            issues.push(`总耗时较慢 (${this.formatTime(result.totalTime)})`);
        }

        // 速度评级
        if (result.speed > 0) {
            if (result.speed < 100 * 1024) {
                score -= 30;
                issues.push(`速度过慢 (${this.formatBytes(result.speed)}/s)`);
            } else if (result.speed < 500 * 1024) {
                score -= 15;
                issues.push(`速度一般 (${this.formatBytes(result.speed)}/s)`);
            }
        }

        console.log(`\n🎯 性能评分: ${score}/100`);

        if (issues.length > 0) {
            console.log('⚠️  问题:');
            issues.forEach(issue => console.log(`  - ${issue}`));
        }

        if (score >= 80) {
            console.log('💯 评级: 优秀');
        } else if (score >= 60) {
            console.log('👍 评级: 良好');
        } else if (score >= 40) {
            console.log('⚠️  评级: 一般');
        } else {
            console.log('❌ 评级: 较差');
        }
    }

    // 并发测试
    async testConcurrent(url, concurrency = 5, count = 20) {
        console.log('\n' + '='.repeat(70));
        console.log(`🚀 并发测试: ${concurrency} 个并发, 共 ${count} 个请求`);
        console.log('='.repeat(70));

        const startTime = this.getTimestamp();
        const results = [];
        let completed = 0;
        let inFlight = 0;
        let index = 0;

        return new Promise((resolve) => {
            const sendNext = () => {
                while (inFlight < concurrency && index < count) {
                    inFlight++;
                    const requestIndex = index++;

                    console.log(`\n[并发请求 ${requestIndex + 1}/${count}] 发送中... (当前并发: ${inFlight})`);

                    this.testSingleRequest(url, { method: 'GET' })
                        .then(result => {
                            results.push(result);
                            completed++;
                            inFlight--;

                            console.log(`[并发请求 ${requestIndex + 1}/${count}] 完成 (剩余: ${count - completed})`);

                            if (completed < count) {
                                sendNext();
                            } else if (completed === count) {
                                const endTime = this.getTimestamp();
                                const totalTime = endTime - startTime;

                                // 计算并发测试统计
                                const successCount = results.filter(r => r.success).length;
                                const totalBytes = results.reduce((sum, r) => sum + r.totalBytes, 0);
                                const avgTime = results.reduce((sum, r) => sum + r.totalTime, 0) / results.length;
                                const avgSpeed = totalBytes / (totalTime / 1000);

                                console.log('\n' + '='.repeat(70));
                                console.log('📊 并发测试报告');
                                console.log('='.repeat(70));
                                console.log(`总请求数: ${count}`);
                                console.log(`成功数: ${successCount}`);
                                console.log(`失败数: ${count - successCount}`);
                                console.log(`成功率: ${((successCount / count) * 100).toFixed(2)}%`);
                                console.log(`总耗时: ${this.formatTime(totalTime)}`);
                                console.log(`平均响应时间: ${this.formatTime(avgTime)}`);
                                console.log(`总数据量: ${this.formatBytes(totalBytes)}`);
                                console.log(`总吞吐量: ${this.formatBytes(avgSpeed)}/s`);
                                console.log(`每秒请求数: ${(count / (totalTime / 1000)).toFixed(2)} req/s`);

                                resolve(results);
                            }
                        });
                }
            };

            // 启动初始并发请求
            for (let i = 0; i < Math.min(concurrency, count); i++) {
                sendNext();
            }
        });
    }

    // 压力测试
    async stressTest(url, duration = 10000, maxConcurrency = 10) {
        console.log('\n' + '='.repeat(70));
        console.log(`💥 压力测试: 持续 ${this.formatTime(duration)}, 最大并发 ${maxConcurrency}`);
        console.log('='.repeat(70));

        const startTime = this.getTimestamp();
        const results = [];
        let requestCount = 0;
        let activeRequests = 0;
        let shouldStop = false;

        return new Promise((resolve) => {
            const sendRequest = () => {
                if (shouldStop || (this.getTimestamp() - startTime) >= duration) {
                    if (activeRequests === 0) {
                        finishTest();
                    }
                    return;
                }

                activeRequests++;
                requestCount++;

                this.testSingleRequest(url, { method: 'GET' })
                    .then(result => {
                        results.push(result);
                        activeRequests--;

                        // 检查是否应该继续
                        if (!shouldStop && (this.getTimestamp() - startTime) < duration) {
                            // 随机延迟后发送下一个请求
                            setTimeout(sendRequest, Math.random() * 100);
                        } else if (activeRequests === 0) {
                            finishTest();
                        }
                    });
            };

            const finishTest = () => {
                shouldStop = true;
                const endTime = this.getTimestamp();
                const totalTime = endTime - startTime;

                const successCount = results.filter(r => r.success).length;
                const totalBytes = results.reduce((sum, r) => sum + r.totalBytes, 0);
                const avgTime = results.length > 0 ?
                    results.reduce((sum, r) => sum + r.totalTime, 0) / results.length : 0;

                console.log('\n' + '='.repeat(70));
                console.log('📊 压力测试报告');
                console.log('='.repeat(70));
                console.log(`测试时长: ${this.formatTime(totalTime)}`);
                console.log(`总请求数: ${requestCount}`);
                console.log(`成功数: ${successCount}`);
                console.log(`失败数: ${requestCount - successCount}`);
                console.log(`成功率: ${requestCount > 0 ? ((successCount / requestCount) * 100).toFixed(2) : 0}%`);
                console.log(`平均响应时间: ${this.formatTime(avgTime)}`);
                console.log(`总数据量: ${this.formatBytes(totalBytes)}`);
                console.log(`平均吞吐量: ${this.formatBytes(totalBytes / (totalTime / 1000))}/s`);
                console.log(`每秒请求数: ${(requestCount / (totalTime / 1000)).toFixed(2)} req/s`);

                resolve(results);
            };

            // 启动初始请求
            for (let i = 0; i < Math.min(maxConcurrency, 3); i++) {
                setTimeout(sendRequest, i * 100);
            }
        });
    }

    // 打印总结报告
    printSummary() {
        console.log('\n' + '='.repeat(70));
        console.log('📋 测试总结报告');
        console.log('='.repeat(70));

        const s = this.summary;
        s.successRate = s.totalTests > 0 ? (s.passedTests / s.totalTests) * 100 : 0;
        s.averageSpeed = s.totalTime > 0 ? s.totalBytes / (s.totalTime / 1000) : 0;

        console.log(`总测试数: ${s.totalTests}`);
        console.log(`成功: ${s.passedTests}`);
        console.log(`失败: ${s.failedTests}`);
        console.log(`成功率: ${s.successRate.toFixed(2)}%`);
        console.log(`总请求数: ${s.totalRequests}`);
        console.log(`总耗时: ${this.formatTime(s.totalTime)}`);
        console.log(`总数据量: ${this.formatBytes(s.totalBytes)}`);
        console.log(`平均速度: ${this.formatBytes(s.averageSpeed)}/s`);

        // 性能趋势分析
        if (this.testResults.length > 1) {
            console.log('\n📈 性能趋势:');
            const times = this.testResults.map(r => r.totalTime);
            const speeds = this.testResults.filter(r => r.speed > 0).map(r => r.speed);

            const avgTime = times.reduce((a, b) => a + b, 0) / times.length;
            const minTime = Math.min(...times);
            const maxTime = Math.max(...times);

            console.log(`  平均耗时: ${this.formatTime(avgTime)}`);
            console.log(`  最快: ${this.formatTime(minTime)}`);
            console.log(`  最慢: ${this.formatTime(maxTime)}`);

            if (speeds.length > 0) {
                const avgSpeed = speeds.reduce((a, b) => a + b, 0) / speeds.length;
                const minSpeed = Math.min(...speeds);
                const maxSpeed = Math.max(...speeds);

                console.log(`  平均速度: ${this.formatBytes(avgSpeed)}/s`);
                console.log(`  最慢速度: ${this.formatBytes(minSpeed)}/s`);
                console.log(`  最快速度: ${this.formatBytes(maxSpeed)}/s`);
            }
        }

        console.log('\n' + '='.repeat(70));
    }

    // 运行完整测试套件
    async runTestSuite(urls, options = {}) {
        console.log('🧪 QBS 性能测试套件');
        console.log('测试配置:');
        console.log(`  目标 URL 数量: ${urls.length}`);
        console.log(`  并发测试: ${options.concurrent ? '是' : '否'}`);
        console.log(`  压力测试: ${options.stress ? '是' : '否'}`);
        console.log('='.repeat(70));

        // 基础测试
        for (const url of urls) {
            await this.testSingleRequest(url, { method: 'GET' });
            // 添加小延迟避免过于频繁
            await new Promise(resolve => setTimeout(resolve, 500));
        }

        // 并发测试
        if (options.concurrent && urls.length > 0) {
            await this.testConcurrent(urls[0], options.concurrency || 5, options.concurrentCount || 20);
        }

        // 压力测试
        if (options.stress && urls.length > 0) {
            await this.stressTest(urls[0], options.stressDuration || 10000, options.maxConcurrency || 10);
        }

        // 打印总结
        this.printSummary();
    }
}

// 使用示例
async function main() {
    const tester = new QBSPerformanceTester();

    const testUrls = [
        'https://www.baidu.com/',
        'https://www.example.com/',
        'https://www.test.com/'
    ];

    // 运行完整测试套件
    await tester.runTestSuite(testUrls, {
        concurrent: true,
        concurrency: 5,
        concurrentCount: 20,
        stress: true,
        stressDuration: 10000,
        maxConcurrency: 10
    });

    // 或者单独运行特定测试
    // await tester.testSingleRequest('https://www.baidu.com/', { method: 'GET' });
    // await tester.testConcurrent('https://www.baidu.com/', 5, 20);
    // await tester.stressTest('https://www.baidu.com/', 10000, 10);
}

// 如果环境支持，运行主函数
if (typeof main === 'function') {
    main().catch(console.error);
}

// 导出测试器（如果支持模块系统）
if (typeof module !== 'undefined' && module.exports) {
    module.exports = QBSPerformanceTester;
}