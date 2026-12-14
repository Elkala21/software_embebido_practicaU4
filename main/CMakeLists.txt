idf_component_register(SRCS "main.c"
                            "system_tasks.c"
                       PRIV_REQUIRES bsp
                                     log)
