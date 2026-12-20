add_library(belka_review STATIC
    reviewsession.h reviewsession.cpp
    commentpopover.h commentpopover.cpp
    sendreviewdialog.h sendreviewdialog.cpp
    reviewsender.h reviewsender.cpp
    prprompt.h prprompt.cpp
    sendprdialog.h sendprdialog.cpp
)
target_include_directories(belka_review PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(belka_review PUBLIC Qt6::Widgets belka_backend belka_theme)
