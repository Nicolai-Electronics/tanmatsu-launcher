pipeline {
    agent none

    stages {
        stage('Build') {
            matrix {
                axes {
                    axis {
                        name 'DEVICE'
                        values 'tanmatsu', 'kami', 'mch2022', 'esp32-p4-function-ev-board', 'hackaday2025'
                    }
                }

                agent {
                    label 'esp-idf'
                }

                stages {
                    stage('Clean') {
                        steps {
                            sh 'git clean -ffdx'
                        }
                    }

                    stage('Compile') {
                        steps {
                            sh 'make build DEVICE="${DEVICE}" FAT=1'
                        }
                    }

                    // GUI test failures mark this stage unstable (and archive the screenshots) but do not fail the build
                    stage('GUI test') {
                        steps {
                            catchError(buildResult: 'SUCCESS', stageResult: 'UNSTABLE') {
                                sh 'make gui-test DEVICE="${DEVICE}"'
                            }
                        }
                        post {
                            unstable {
                                archiveArtifacts artifacts: "build/host-${DEVICE}/gui-test/**/*.png", allowEmptyArchive: true
                            }
                        }
                    }

                    stage('Merge') {
                        steps {
                            sh 'make merge DEVICE="${DEVICE}" FAT=1'
                        }
                    }

                    stage('Archive') {
                        steps {
                            sh '''
                                OUT="dist/${DEVICE}"
                                SRC="build/${DEVICE}"
                                mkdir -p "${OUT}"
                                cp "${SRC}"/*.bin "${OUT}/"
                                cp "${SRC}"/*.elf "${OUT}/"
                                cp "${SRC}"/bootloader/*.bin "${SRC}"/bootloader/*.elf "${OUT}/"
                                cp "${SRC}"/partition_table/*.bin "${OUT}/"
                            '''
                            dir('dist') {
                                archiveArtifacts artifacts: "${DEVICE}/*.bin, ${DEVICE}/*.elf", fingerprint: true
                            }
                        }
                    }
                }
            }
        }
    }
}
